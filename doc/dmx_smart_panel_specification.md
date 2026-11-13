# Technical Specification & System Architecture
## ESP32-S3 DMX Smart Panel, Art-Net Fallback Node & Selective Preset Recorder

**Target Audience:** Autonomous AI Agent Workflow (Antigravity) / Embedded Systems Lead  
**Document Version:** 2.0.0  
**Status:** Architecture Frozen / Ready for Implementation  
**Technology Stack:** Native ESP-IDF v5.x (C++17), FreeRTOS, LVGL v8/v9, EEZ Studio, LwIP BSD Sockets, LittleFS / SPIFFS  
**Target Hardware:** ESP32-S3 (8/16MB Octal PSRAM, 16MB Quad/Octal Flash), 4.0" (480x480) ST7701S RGB-EDMA Touch Display with Goodix GT911 I2C, Industrially Isolated TTL-to-RS485 Transceiver.

---

## 1. Executive Summary & Core Requirements

The device serves as an autonomous **DMX512 / Art-Net Smart Bridge and Selective Preset Panel** designed for permanent and stage installations (specifically paired with MA Lighting **dot2 onPC**):

1. **Active Art-Net ⇄ DMX512 Bridge (Live Stage Mode):**
   * Acts as a network-to-DMX node, replacing physical USB-DMX dongles.
   * Receives Art-Net frames (Universe 1 / Subnet 0) via Wi-Fi UDP port 6454.
   * Transmits DMX512 at strict 40 Hz via a galvanically isolated RS-485 transceiver.
2. **Deterministic Failover-Merge (dot2 Offline Fallback):**
   * Continuously monitors heartbeat of dot2 onPC (`timeout = 1500 ms`).
   * Upon timeout or desk shutdown: Autonomous takeover of the DMX bus without blackouts, relay clicking, or glitches.
   * Holds the last frame or seamlessly transitions to a configured fallback preset.
3. **Selective Snapshot Recording & Partial Presets (Fixture Masking):**
   * Records snapshots directly from the live Art-Net stream via Long-Press (>1.5s) on preset tiles.
   * Allows selective masking via a modal dialog (e.g., capture only Moving Heads, Front Light, Back/FX, or All).
   * Supports arbitrary, fragmented fixture patches across the universe (multiple non-contiguous channel ranges).
4. **Autonomous Replay & Mask-Aware Crossfade Engine:**
   * Recalls full or partial presets with linear interpolation over a user-defined fade time (`0` to `5000 ms`).
   * Channels excluded by the mask remain completely untouched, allowing smooth parallel operation (e.g., repositioning moving heads while band front-lighting remains unchanged).

---

## 2. Hardware Architecture & Electrical Safety

```
+-----------------------------------------------------------------------------------+
| ESP32-S3 MCU & DISPLAY BOARD (Logic Ground: GND_MCU)                              |
|                                                                                   |
|  [ESP32-S3 WROOM - 8-Pin Rear Expansion Header]                                   |
|   - 3.3V Logic Level TX / 5V Supply Rail                                          |
|   - Pin 6: GPIO 40 (L1 / UART1 TX) --------+                                      |
|   - Pin 1: +5V Out ---------------------+  |                                      |
|   - Pin 2: GND_MCU -------------------+ |  |                                      |
+--------------------------------------│--│--│--------------------------------------+
                                       │  │  │
                    ===================│==│==│==================== [1 kV Galvanic Barrier]
                                       │  │  │
+--------------------------------------│--│--│--------------------------------------+
| ISOLATED RS-485 TRANSCEIVER MODULE   │  │  │                                      |
| (e.g. ADM2483 / ISO3082 or B0505S + MAX3485 + Digital Isolator)                   |
|                                      v  v  v                                      |
|  [Logic Side]:                      GND VCC TXD                                   |
|                                                                                   |
|  [DC-DC Isolation Block (B0505S)] -- Generates Isolated Floating 5V Rail          |
|                                                                                   |
|  [Bus Side]:                        GND_ISO   B- (Data -)   A+ (Data +)           |
+----------------------------------------│-----------│-------------│----------------+
                                         │           │             │
                                         v           v             v
+-----------------------------------------------------------------------------------+
| NEUTRIK XLR D-NORM FEMALE CONNECTOR (Stage DMX Bus)                               |
|  - Pin 1: Isolated Ground / Shield (GND_ISO)                                      |
|  - Pin 2: Data Complementary (B- / Inverted)                                      |
|  - Pin 3: Data True (A+ / Non-Inverted)                                           |
+-----------------------------------------------------------------------------------+
```

### 2.1 Critical Electrical Ground Isolation
* **CRITICAL MANDATE:** Under no circumstances may `GND_MCU` (ESP32 Ground) be bridged with `GND_ISO` (XLR Pin 1).
* Breaking this boundary bypasses galvanic isolation and exposes the display board to ground loops, phase differentials, and inductive voltage spikes from stage dimmer racks and moving head power supplies.

### 2.2 Board Pin Assignment (4.0" 480x480 Smart Display)
* **RGB Interface (ST7701S):** Uses 16 dedicated GPIOs for parallel RGB565 data, clock, DE, HSYNC, VSYNC.
* **Touch Interface (GT911):** Uses dedicated I2C lines (`SDA`, `SCL`, `INT`, `RST`).
* **PSRAM / Flash:** Dedicated Octal SPI lines (GPIO 33–37 reserved, strictly unavailable).
* **DMX UART Output (8-Pin Rear Header):** Mapped via GPIO Matrix to **GPIO 40** (`L1`, Pin 6 on 8-pin header, `UART1 TX`). This keeps `UART0` (`GPIO 43`/`44`) dedicated to `/dev/ttyUSB0` logging and prevents ROM boot messages from leaking onto the DMX512 bus. Pin `DE`/`RE` on the RS-485 module is either tied high on the module or driven high via **GPIO 2** (`L2`, Pin 7 on 8-pin header) for permanent transmit mode. Power to the isolated RS-485 module's logic/DC-DC side is supplied from **Pin 1 (`+5V`)** and **Pin 2 (`GND_MCU`)**.

---

## 3. Storage Architecture: Binary Blobs & Fragmented Patch Masks

### 3.1 Flash File System (LittleFS / SPIFFS)
To eliminate latency, heap fragmentation, and garbage collection pauses during live shows, DMX frame data and metadata are strictly separated:

* **Preset Binary Storage (`/spiffs/scenes/s_XX.bin`):**
  * Fixed-size binary file: Exactly **576 Bytes**.
  * Bytes 0–511 (512 Bytes): Raw DMX channel payload ($0\dots255$).
  * Bytes 512–575 (64 Bytes): 512-bit channel mask.
    * Bit $n = 1$: Channel is controlled by this preset.
    * Bit $n = 0$: Channel is ignored during playback.
  * Direct read/write using `fread()` / `fwrite()` in $< 3\,\text{ms}$. Zero JSON parsing for channel data.

* **Configuration & Patch Definition (`/spiffs/config/meta.json`):**
  * Contains human-readable scene names, fade durations, UI color codes, and multi-range fixture group mappings.

### 3.2 Patch Definition Structure (`meta.json`)
Supports non-contiguous, fragmented channel allocations across the universe:

```json
{
  "version": 2,
  "failover_timeout_ms": 1500,
  "default_fallback_scene": 1,
  "auto_fade_on_failover": true,
  "groups": [
    {
      "id": 1,
      "name": "Moving Heads",
      "ranges": [
        { "start": 49, "end": 64 },
        { "start": 81, "end": 96 },
        { "start": 120, "end": 135 }
      ],
      "single_channels": [200]
    },
    {
      "id": 2,
      "name": "Front Light",
      "ranges": [
        { "start": 1, "end": 12 },
        { "start": 30, "end": 34 }
      ],
      "single_channels": []
    },
    {
      "id": 3,
      "name": "Back / FX",
      "ranges": [
        { "start": 13, "end": 28 },
        { "start": 100, "end": 115 }
      ],
      "single_channels": [150, 151]
    }
  ],
  "scenes": [
    { "id": 1, "name": "Warmweiß Bühne", "fade_ms": 2000, "color": "#FFB300", "is_empty": false },
    { "id": 2, "name": "Party Rot",       "fade_ms": 0,    "color": "#F43F5E", "is_empty": false },
    { "id": 3, "name": "MH Position 1",   "fade_ms": 1500, "color": "#00E5FF", "is_empty": false },
    { "id": 4, "name": "Band Solo",       "fade_ms": 2000, "color": "#8B5CF6", "is_empty": false },
    { "id": 5, "name": "Pausenlicht",     "fade_ms": 2500, "color": "#10B981", "is_empty": false },
    { "id": 6, "name": "Slot 6",          "fade_ms": 1000, "color": "#64748B", "is_empty": true  }
  ]
}
```

### 3.3 Binary File Structure (`DmxPresetFile`)
```cpp
#pragma pack(push, 1)
struct DmxPresetFile {
    uint8_t dmx_values[512];   // Raw DMX values (1-based DMX channels 1-512 mapped to 0-511)
    uint8_t channel_mask[64];  // Bitmask: bit (ch % 8) in byte (ch / 8)
};
#pragma pack(pop)
static_assert(sizeof(DmxPresetFile) == 576, "DmxPresetFile must be exactly 576 bytes");
```

---

## 4. Software Architecture: Model-View-Presenter & Hybrid Bus

To guarantee thread safety, zero jitter, and deterministic rendering, communication is divided into synchronous commands (downstream) and asynchronous system events (upstream).

```
+-----------------------------------------------------------------------------------------------------------------+
|                                          PRESENTATION LAYER (Core 1)                                            |
|                                                                                                                 |
|   +------------------------------------+                         +------------------------------------------+   |
|   |   EEZ Studio / LVGL UI (C Code)    | <--- [Data-Binding] --->|      UI Presenter / Adapter (C++)        |   |
|   |   - Generated widgets & screens    |      (eez::set_var)     |      - Processes touch inputs            |   |
|   |   - 480x480 Viewports              |                         |      - Direct invocation of Domain API   |   |
|   +------------------------------------+                         +------------------------------------------+   |
+-----------------------------------------------------------------------│-----------------------▲-----------------+
                                                                        │                       │
                                                      1. Synchronous    │                       │ 2. Asynchronous
                                                         Command Calls  │                          System Events
                                                         (Mutex-locked) │                          (esp_event)
                                                                        ▼                       │
+-----------------------------------------------------------------------------------------------│-----------------+
|                                         BUSINESS LOGIC & DOMAIN (Shared)                      │                 |
|                                                                                               │                 |
|   +---------------------------------------------------------------------------------------+   │                 |
|   | SceneService (C++ Singleton Domain Controller)                                        |   │                 |
|   |  - recallScene(id)        --> Loads raw buffer & initiates crossfader engine          |   │                 |
|   |  - snapshotCurrent(id, mask) -> Freezes live buffer & commits /spiffs/scenes/s_XX.bin |   │                 |
|   |  - renameScene(id, name)  --> Writes /spiffs/config/meta.json                         |   │                 |
|   |  - Failover State Machine: [BOOT] --> [STREAMING_DOT2] <==Timeout==> [STANDALONE]     |---┘                 |
|   +---------------------------------------------------------------------------------------+                     |
|                                     │                                         │                                 |
|                        Snapshot I/O Queue                               DMX Buffer Lock                         |
|                                     v                                         v                                 |
|   +------------------------------------------------------+   +----------------------------------------------+   |
|   | Storage Worker (TaskStorage)                         |   | Triple DMX Frame Buffer (SRAM)               |   |
|   |  - Asynchronous flash writer                         |   |  - Buffer 1: Art-Net Ingest (UDP)            |   |
|   |  - Non-blocking to UI thread                         |   |  - Buffer 2: Active DMX Output Frame (UART)  |   |
|   |                                                      |   |  - Buffer 3: Staging / Snapshot Frame        |   |
|   +------------------------------------------------------+   +----------------------------------------------+   |
+---------------------------------------------------------------------------------------▲-------------------------+
                                                                                        │
                                                                       Zero-Copy Sync   │ DMA Stream
                                                                                        ▼
+-----------------------------------------------------------------------------------------------------------------+
|                                        HARDWARE & ENGINES (Core 0 - Realtime)                                   |
|                                                                                                                 |
|   +------------------------------------------------------+   +----------------------------------------------+   |
|   | Art-Net Receiver Engine                              |   | DMX512 Transmitter Engine                    |   |
|   |  - LwIP BSD Socket (UDP 6454)                        |   |  - ESP-IDF Hardware UART1 (GPIO 43)          |   |
|   |  - Non-blocking select() / recvfrom()                |   |  - Hardware Break (>88us) & MAB (>8us)       |   |
|   |  - Heartbeat Watchdog (>1500 ms = Standalone)        |   |  - 40 Hz cyclic DMA output (25 ms period)     |   |
|   +------------------------------------------------------+   +----------------------------------------------+   |
+-----------------------------------------------------------------------------------------------------------------+
```

### 4.1 Hybrid Communication Rules
1. **Downstream (UI ➔ Domain):** Direct, synchronous C++ member calls on `SceneService::instance()` protected by short mutex acquisitions ($< 50\,\mu\text{s}$). Returns immediate `bool` status to provide instant UI feedback without queue latency.
2. **Upstream (Domain ➔ UI):** Asynchronous publication via default `esp_event` loop. Handles status changes (`EVENT_DOT2_CONNECTED`, `EVENT_DOT2_TIMEOUT`, `EVENT_SCENE_SAVED`). UI presenter consumes events and updates EEZ variables via thread-safe UI adapters.

---

## 5. FreeRTOS Multi-Core Scheduling & Task Pinning

DMX512 requires rigid timing: A Break signal must be held low for $\ge 88\,\mu\text{s}$, followed by a Mark-After-Break (MAB) of $\ge 8\,\mu\text{s}$, followed by 513 bytes at 250 kBd. Any interrupt or cache stall caused by flash writes or display rendering would cause visible flicker on stage.

| Task Name | Core Affinity | Priority | Stack Size | Function & Timing Policy |
| :--- | :--- | :--- | :--- | :--- |
| **`TaskDmxOut`** | **Core 0** | **5** (Realtime) | 4096 B | Drives cyclic 40 Hz (25 ms) UART transmission via `vTaskDelayUntil()`. Generates hardware break/MAB and outputs 513 bytes. |
| **`TaskArtNet`** | **Core 0** | **4** (High) | 4096 B | Listens on UDP port 6454 using BSD socket `recvfrom()`. Ingests Universe 1 and refreshes watchdog timestamp. |
| **`TaskUI`** | **Core 1** | **2** (Normal) | 8192 B | Executes `lv_timer_handler()` every 10 ms. Polls GT911 touch over I2C and synchronizes display buffer via EDMA. |
| **`TaskStorage`**| **Core 1** | **1** (Low) | 4096 B | Background file writer. Receives 576-byte preset write requests via FreeRTOS queue; executes flash I/O without stalling UI. |

---

## 6. Implementation Specifications: Drivers & Engines

### 6.1 Native ESP-IDF DMX512 UART Driver (`dmx_engine.c`)
Generates exact timing using hardware line inversion:

```c
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define DMX_UART_NUM      UART_NUM_1
#define DMX_TX_PIN        GPIO_NUM_40  // Pin 6 (L1) on 8-pin rear header
#define DMX_DE_PIN        GPIO_NUM_2   // Pin 7 (L2) on 8-pin rear header (driven HIGH for TX mode)
#define DMX_FRAME_SIZE    513  // 1 Startcode (0x00) + 512 DMX channels

static uint8_t dmx_tx_buffer[DMX_FRAME_SIZE];
static SemaphoreHandle_t dmx_mutex = NULL;

void dmx_engine_init(void) {
    dmx_mutex = xSemaphoreCreateMutex();
    memset(dmx_tx_buffer, 0, sizeof(dmx_tx_buffer));

    uart_config_t cfg = {
        .baud_rate  = 250000,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_2,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_param_config(DMX_UART_NUM, &cfg);
    uart_set_pin(DMX_UART_NUM, DMX_TX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_driver_install(DMX_UART_NUM, 1024, 0, 0, NULL, 0);
}

void dmx_transmit_frame(void) {
    // 1. Hardware Break: Force TX line to SPACE (LOW) for 100 us
    uart_set_line_inverse(DMX_UART_NUM, UART_SIGNAL_TXD_INV);
    esp_rom_delay_us(100);

    // 2. Mark-After-Break (MAB): Restore TX line to MARK (HIGH) for 12 us
    uart_set_line_inverse(DMX_UART_NUM, UART_SIGNAL_INV_DISABLE);
    esp_rom_delay_us(12);

    // 3. Write Start Code 0x00 followed by 512 channels via UART FIFO/DMA
    if (xSemaphoreTake(dmx_mutex, pdMS_TO_TICKS(5)) == pdTRUE) {
        uart_write_bytes(DMX_UART_NUM, (const char*)dmx_tx_buffer, DMX_FRAME_SIZE);
        uart_wait_tx_done(DMX_UART_NUM, pdMS_TO_TICKS(25));
        xSemaphoreGive(dmx_mutex);
    }
}
```

### 6.2 Mask-Aware Replay & Crossfade Engine (`fader_engine.cpp`)
Interpolates only channels permitted by the active bitmask:

```cpp
#include <stdint.h>
#include <string.h>
#include "esp_timer.h"

struct FaderEngine {
    uint8_t  start_values[512];
    uint8_t  target_values[512];
    uint8_t  active_mask[64];
    int64_t  start_time_us;
    int64_t  duration_us;
    bool     is_fading;
};

static FaderEngine fader;

void Fader_Start(const uint8_t* current_output, const uint8_t* new_target, const uint8_t* mask, uint32_t fade_ms) {
    memcpy(fader.start_values, current_output, 512);
    memcpy(fader.target_values, new_target, 512);
    memcpy(fader.active_mask, mask, 64);

    if (fade_ms == 0) {
        fader.is_fading = false;
        return;
    }

    fader.start_time_us = esp_timer_get_time();
    fader.duration_us = (int64_t)fade_ms * 1000;
    fader.is_fading = true;
}

void Fader_ProcessStep(uint8_t* output_buffer) {
    if (!fader.is_fading) return;

    int64_t elapsed = esp_timer_get_time() - fader.start_time_us;
    float progress = (float)elapsed / (float)fader.duration_us;
    if (progress >= 1.0f) progress = 1.0f;

    for (int ch = 0; ch < 512; ch++) {
        // Evaluate 1-bit channel mask
        bool is_masked = (fader.active_mask[ch / 8] & (1 << (ch % 8))) != 0;

        if (is_masked) {
            int16_t delta = (int16_t)fader.target_values[ch] - (int16_t)fader.start_values[ch];
            output_buffer[ch] = (uint8_t)(fader.start_values[ch] + (delta * progress));
        }
        // Unmasked channels remain completely unmodified in output_buffer
    }

    if (progress >= 1.0f) {
        fader.is_fading = false;
    }
}
```

---

## 7. UI Layout & Touch Interaction (480x480 EEZ Studio)

```
+-------------------------------------------------------+
|  TOP BAR:  [● dot2 LIVE]   U:1 (Ch 1-512)   [BLACKOUT]| (52 px)
+-------------------------------------------------------+
|  MAIN PRESET GRID (6 Slots):                          |
|  +-----------------+ +-----------------+              |
|  | #01 [ACTIVE]    | | #02             |              |
|  | Warmweiß Bühne  | | Party Rot       |              |
|  | ⏱ Fade: 2.0s    | | ⏱ Cut (0s)      |              |
|  +-----------------+ +-----------------+              |
|  +-----------------+ +-----------------+              |
|  | #03             | | #04             |              |
|  | MH Position 1   | | Band Solo       |              |
|  | ⏱ Fade: 1.5s    | | ⏱ Fade: 2.0s    |              |
|  +-----------------+ +-----------------+              |
|  +-----------------+ +-----------------+              |
|  | #05             | | #06             |              |
|  | Pausenlicht     | | [+] [SNAPSHOT]  |              |
|  | ⏱ Fade: 2.5s    | | (Empty Slot)    |              |
|  +-----------------+ +-----------------+              |
+-------------------------------------------------------+
|  BOTTOM BAR:  [🎛 Presets]  [⏺ Rec]  [⌨ Rename] [⚙ Setup]| (58 px)
+-------------------------------------------------------+

LONG-PRESS MODAL OVERLAY (>1.5s on any preset tile):
+-------------------------------------------------------+
|       +---------------------------------------+       |
|       |         RECORD PRESET #03             |       |
|       |     Overwrite "MH Position 1"?        |       |
|       +---------------------------------------+       |
|       | Select Fixture Mask for Capture:      |       |
|       |                                       |       |
|       | [  ALL FIXTURES (Full Universe)  ]    |       |
|       |                                       |       |
|       | [x] MOVING HEADS   (Multi-Range)      |       |
|       | [ ] FRONT LIGHT    (Ch 1-12, 30-34)   |       |
|       | [ ] BACK / FX      (Ch 13-28, 100-115)|       |
|       +---------------------------------------+       |
|       | [ CANCEL ]             [ SAVE 💾 ]    |       |
|       +---------------------------------------+       |
+-------------------------------------------------------+
```

### 7.1 Touch Interaction Rules
* **Short Tap on Preset:** Recalls the selected scene (in standalone mode). Triggers linear crossfade on masked channels.
* **Long Press on Preset (>1.5s):** Freezes the current live Art-Net input and opens the Fixture Mask Selection modal.
* **Modal Logic:** Selecting `[ALL]` sets all 64 bytes of the mask to `0xFF`. Selecting individual groups aggregates ranges and sets corresponding bits.
* **Blackout Button:** Forces all 512 channels to 0 immediately (overrides fader engine).

---

## 8. Extensibility: Future dot2 Showfile Ingestion

The architecture is prepared for direct patch synchronisation with dot2 onPC without requiring firmware modifications:

1. **dot2 XML Structure:** dot2 `.show` archives contain uncompressed XML trees listing all fixtures, patch addresses, footprints, and user groups under `<Fixture>` and `<Group>` tags.
2. **Ingestion Paths:**
   * **Offline:** Python script parses `.show` XML and emits `/spiffs/config/meta.json`.
   * **Embedded HTTP Server:** ESP32 web server accepts `.show` uploads via browser, parses XML nodes, and directly writes group ranges to `meta.json`.
   * **Live Web-Remote Sync:** ESP32 connects via Wi-Fi to the dot2 onPC telnet console (port 30000) or HTTP Web-Remote (port 80) to automatically query active group names and DMX patches.

---

## 9. Project Directory & Build Configuration

```
dmx-smart-panel-idf/
├── CMakeLists.txt
├── sdkconfig.defaults
├── partitions.csv
├── main/
│   ├── CMakeLists.txt
│   ├── idf_component.yml
│   ├── main.cpp
│   ├── dmx_engine.c
│   ├── dmx_engine.h
│   ├── artnet_service.c
│   ├── artnet_service.h
│   ├── fader_engine.cpp
│   ├── fader_engine.h
│   ├── scene_service.cpp
│   ├── scene_service.h
│   └── display_hal.c
└── components/
    └── eez_ui/
        ├── CMakeLists.txt
        ├── src/
        └── include/
```

### 9.1 Partition Table (`partitions.csv`)
```csv
# Name,   Type, SubType, Offset,  Size, Flags
nvs,      data, nvs,     0x9000,  0x6000,
phy_init, data, phy,     0xf000,  0x1000,
factory,  app,  factory, 0x10000, 0x300000,  # 3 MB App Binary
storage,  data, spiffs,  0x310000,0x400000,  # 4 MB SPIFFS / LittleFS
```

### 9.2 Key Compiler Flags (`sdkconfig.defaults`)
```ini
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
CONFIG_SPIRAM_SPEED_80M=y
CONFIG_FREERTOS_HZ=1000
CONFIG_ESP32S3_DEFAULT_CPU_FREQ_240=y
CONFIG_LWIP_MAX_SOCKETS=16
```

---

## 10. Directive for Antigravity AI Agent

When implementing this codebase:
1. **Maintain Zero-Copy Integrity:** Never use dynamic heap allocation (`malloc` or `new`) inside `TaskDmxOut` or `TaskArtNet`.
2. **Adhere Strictly to Multi-Core Pinning:** Ensure network/DMX tasks remain bound to Core 0; keep LVGL, touch polling, and file system writes on Core 1.
3. **Preserve Bitmask Math:** Always use `mask[ch / 8] & (1 << (ch % 8))` for fast, jitter-free channel checking inside the 40 Hz fader loop.
4. **Enforce Isolation Safety:** Confirm pin mappings match the schematic; never share MCU ground with XLR chassis ground.