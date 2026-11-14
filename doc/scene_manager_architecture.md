# `scene_manager` Component Architecture

## 1. Purpose & Scope

`scene_manager` is the central domain controller for **DMX source arbitration, standalone scene recall, selective snapshot recording, and mask-aware crossfading**:

- **Source Arbitration / Failover:**
  - `MODE_LIVE`: Passes live sACN input (`artnet_get_dmx()`) through to the DMX output buffer.
  - `MODE_STANDALONE`: Outputs the active standalone scene buffer (entered on boot if sACN is offline, on `ARTNET_EVENT_OFFLINE`, or when the user manually recalls a scene).
  - `MODE_BLACKOUT`: Forces all 512 channels to `0` immediately (non-destructive; releasing blackout restores the previous output).
- **Scene Recall & Multi-Scene Layering (Short Press):** Loads the 576-byte `dmx_preset_file_t` from `storage_service` RAM cache and tracks active scenes via a 12-bit `active_slots_mask`:
  - **Activating an inactive scene:** Any currently active scenes whose 64-byte `channel_mask` overlaps the newly selected scene's `channel_mask` are automatically deselected, while non-overlapping scenes (e.g., *Frontlight* + *Backlight* + *Moving Heads*) remain active together. Starts a linear crossfade (`fade_ms`) on the new scene's masked channels (`mask[ch / 8] & (1 << (ch % 8))`); unmasked channels remain untouched.
  - **Toggling an already-active scene:** Clears its bit in `active_slots_mask` and crossfades its masked channels back to `0` (`fade_ms`). Because overlapping active scenes are always deselected on activation, active scenes are mutually disjoint and toggling one off never clobbers another.
  - **Rapid multi-scene taps:** `start_fader_locked()` snaps any previous in-flight fade to its target values before starting the next fade so channels are never left mid-fade.
- **Scene Storage (Long Press):** Freezes a snapshot of the current live sACN frame (or current DMX output if offline), applies the user-selected 64-byte fixture mask, name, and UI tile color (`color_hex`), and queues an async write to `TaskStorage` (`storage_save_preset_async()`).

---

## 2. Does `scene_manager` Need Its Own Task?

**No — it does not need a separate FreeRTOS task.**

| Responsibility | Where it runs | Why |
| :--- | :--- | :--- |
| **40 Hz Crossfade & Frame Composition** | `TaskDmxOut` (Core 0, Prio 5) calls `scene_manager_render_frame(out_512)` every 25 ms | Fades are guaranteed frame-accurate with the 40 Hz DMX512 Break/MAB/UART transmission, with zero extra context switches or double-buffering lag. |
| **Failover Transitions** | `esp_event` handler on `ARTNET_EVENTS` (`ONLINE` / `OFFLINE`) | Reacts immediately to sACN stream start/timeout; triggers fallback scene recall (`default_fallback_scene`, `auto_fade_on_failover`). |
| **Recall / Snapshot Commands** | Caller context (`lvgl_port_task` on Core 1) via `portMUX_TYPE` spinlock | Sub-microsecond state/target update; never blocks the UI. |
| **Flash Persistence** | `TaskStorage` (Core 1, Prio 1) | `storage_save_preset_async()` handles NVS + SPIFFS writes asynchronously. |

---

## 3. Data Model & Fader State

```c
typedef enum {
    SCENE_SOURCE_STANDALONE = 0,
    SCENE_SOURCE_LIVE_SACN,
} scene_source_mode_t;

typedef struct {
    scene_source_mode_t source_mode;
    bool                blackout;
    uint16_t            active_slots_mask;  // bit i = 1 if slot i (0..STORAGE_MAX_SCENES-1) is active
    bool                is_fading;
} scene_manager_state_t;
```

Inside `scene_manager.c` (all static, zero heap allocation):
- `s_output_buf[512]`: Current standalone/faded DMX output.
- `s_fader`: `start_values[512]`, `target_values[512]`, `active_mask[64]`, `start_time_us`, `duration_us`, `is_fading`.
- `s_frozen_snapshot[512]`: Captured on Long Press when opening the Record Modal, so live sACN changes while the user picks fixture groups don't alter what gets saved.

### 3.1 Visual Guide: Channel Masking & Multi-Scene Layering

Every saved preset (`dmx_preset_file_t`) has two parts:
1. **`dmx_values[512]`** — the target DMX values (`0..255`) for all 512 channels.
2. **`channel_mask[64]`** — 512 bits (1 bit per DMX channel, `mask[ch / 8] & (1 << (ch % 8))`) acting as a **stencil**. Only channels with bit `= 1` are affected when that scene is recalled or turned off; channels with bit `= 0` are left untouched.

```text
DMX Universe (512 channels)
├──── Frontlight ────┼──── Backlight ─────┼─── Moving Heads ──┼──── Effect ────┤
ch: 1..32              33..64               65..128             129..512

Scene 1 ("Front Warm"):   [11111111...] [00000000...] [00000000...] [00000000...]
Scene 2 ("Back Blue"):    [00000000...] [11111111...] [00000000...] [00000000...]
Scene 3 ("Front Cool"):   [11111111...] [00000000...] [00000000...] [00000000...]
Scene 4 ("All Show"):     [11111111...] [11111111...] [11111111...] [11111111...]
```

Because `scene_manager` automatically deselects any active scene whose `channel_mask` overlaps a newly selected scene (`(mask_A[i] & mask_B[i]) != 0`), **all active scenes always own separate, non-overlapping channels**:

| Step | User Action | Overlap Check | Active Scenes (`active_slots_mask`) | DMX Output Behavior |
| :--- | :--- | :--- | :--- | :--- |
| 1 | Tap **Scene 1** (*Front Warm*) | None active | `{1}` | Channels `1..32` fade to Scene 1 |
| 2 | Tap **Scene 2** (*Back Blue*) | Scene 1 ∩ Scene 2 = `∅` | `{1, 2}` | Channels `33..64` fade to Scene 2; `1..32` stay on Scene 1 |
| 3 | Tap **Scene 3** (*Front Cool*) | Scene 1 ∩ Scene 3 ≠ `∅` (deselects 1); Scene 2 ∩ Scene 3 = `∅` | `{2, 3}` | Channels `1..32` fade to Scene 3; `33..64` stay on Scene 2 |
| 4 | Tap **Scene 2** again | Already active → Toggle OFF | `{3}` | Channels `33..64` fade to `0`; `1..32` stay on Scene 3 |
| 5 | Tap **Scene 4** (*All Show*) | Overlaps Scene 3 (deselects 3) | `{4}` | All `1..512` fade to Scene 4 |

---

## 4. Long-Press Store Workflow

```mermaid
sequenceDiagram
    participant UI as LVGL (Core 1)
    participant SM as scene_manager
    participant ST as TaskStorage (Core 1)

    Note over UI: User long-presses SceneButton slot N
    UI->>SM: scene_manager_capture_staging()
    Note over SM: Freezes current sACN (or output) into s_frozen_snapshot[512]
    UI->>UI: Open Record Preset Modal (slot N, fixture group checkboxes)
    Note over UI: User selects groups (or ALL), name, color and taps SAVE
    UI->>SM: scene_manager_save_staged(slot_n, name, group_bits, color_hex)
    SM->>ST: storage_build_channel_mask(group_bits, preset.channel_mask)
    SM->>ST: storage_save_preset_async(slot_n, &preset, &meta)
    SM-->>UI: SCENE_EVENT_SAVED (esp_event)
```

---

## 5. Public API (`main/scene_manager.h`)

```c
ESP_EVENT_DECLARE_BASE(SCENE_EVENTS);

typedef enum {
    SCENE_EVENT_STATE_CHANGED = 0,  // source_mode / active_slots_mask / blackout changed
    SCENE_EVENT_SAVED,              // payload: uint8_t slot_index
} scene_event_id_t;

esp_err_t scene_manager_init(void);

esp_err_t scene_manager_recall(uint8_t slot_index);
esp_err_t scene_manager_capture_staging(void);
esp_err_t scene_manager_save_staged(uint8_t slot_index,
                                    const char *name,
                                    uint8_t group_selection_bits,
                                    uint32_t color_hex);

void      scene_manager_set_blackout(bool enabled);
void      scene_manager_get_state(scene_manager_state_t *out_state);

/* Called at 40 Hz by TaskDmxOut on Core 0 (zero heap allocation) */
void      scene_manager_render_frame(uint8_t out_dmx_512[512]);
```
