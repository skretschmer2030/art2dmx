# `scene_manager` Component Architecture

## 1. Purpose & Scope

`scene_manager` is the central domain controller for **DMX source arbitration, standalone scene recall, selective snapshot recording, and mask-aware crossfading**:

- **Source Arbitration / Failover:**
  - `MODE_LIVE`: Passes live sACN input (`artnet_get_dmx()`) through to the DMX output buffer.
  - `MODE_STANDALONE`: Outputs the active standalone scene buffer (entered on boot if sACN is offline, on `ARTNET_EVENT_OFFLINE`, or when the user manually recalls a scene).
  - `MODE_BLACKOUT`: Forces all 512 channels to `0` immediately (non-destructive; releasing blackout restores the previous output).
- **Scene Recall (Short Press):** Loads the 576-byte `dmx_preset_file_t` from `storage_service` RAM cache and starts a linear crossfade (`fade_ms`) on masked channels only (`mask[ch / 8] & (1 << (ch % 8))`). Unmasked channels remain untouched.
- **Scene Storage (Long Press):** Freezes a snapshot of the current live sACN frame (or current DMX output if offline), applies the user-selected 64-byte fixture mask, and queues an async write to `TaskStorage` (`storage_save_preset_async()`).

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
    uint8_t             active_slot;      // 0..STORAGE_MAX_SCENES-1 (or 0xFF if none)
    bool                is_fading;
    uint8_t             fade_progress_pct;
} scene_manager_state_t;
```

Inside `scene_manager.c` (all static, zero heap allocation):
- `s_output_buf[512]`: Current standalone/faded DMX output.
- `s_fader`: `start_values[512]`, `target_values[512]`, `active_mask[64]`, `start_time_us`, `duration_us`, `is_fading`.
- `s_frozen_snapshot[512]`: Captured on Long Press when opening the Record Modal, so live sACN changes while the user picks fixture groups don't alter what gets saved.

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
    Note over UI: User selects groups (or ALL) and taps SAVE
    UI->>SM: scene_manager_save_staged(slot_n, group_bits)
    SM->>ST: storage_build_channel_mask(group_bits, preset.channel_mask)
    SM->>ST: storage_save_preset_async(slot_n, &preset, &meta)
    SM-->>UI: SCENE_EVENT_SAVED (esp_event)
```

---

## 5. Proposed Public API (`main/scene_manager.h`)

```c
ESP_EVENT_DECLARE_BASE(SCENE_EVENTS);

typedef enum {
    SCENE_EVENT_STATE_CHANGED = 0,  // source_mode / active_slot / blackout changed
    SCENE_EVENT_SAVED,              // payload: uint8_t slot_index
} scene_event_id_t;

esp_err_t scene_manager_init(void);

esp_err_t scene_manager_recall(uint8_t slot_index);
esp_err_t scene_manager_capture_staging(void);
esp_err_t scene_manager_save_staged(uint8_t slot_index, uint8_t group_selection_bits);

void      scene_manager_set_blackout(bool enabled);
void      scene_manager_get_state(scene_manager_state_t *out_state);

/* Called at 40 Hz by TaskDmxOut on Core 0 (zero heap allocation) */
void      scene_manager_render_frame(uint8_t out_dmx_512[512]);
```
