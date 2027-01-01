# art2dmx

ESP-IDF smart touch-panel firmware that bridges **Art-Net v4** over Wi-Fi to hardware **DMX512-A** output — with built-in **standalone scene recording, selective fixture-group layering, smooth crossfades, blackout control, and a web configuration UI**.

Designed so a venue lighting console (e.g., MA dot2 onPC) can control the rig live, while everyday staff can recall stored lighting scenes directly from a wall-mounted touchscreen even when the console is offline.

## Key Features

- **Art-Net v4 Receiver (UDP 6454):** Supports `ArtPoll` / `ArtPollReply` discovery and `ArtDmx` live pass-through with configurable universe and automatic failover watchdog.
- **Hardware DMX512-A Output:** 250 kBd 8N2 output with precise 100 µs Break and 12 µs MAB, phase-locked to incoming Art-Net packets when online and strict 40 Hz refresh during standalone playback or fades.
- **16 Standalone Scene Presets (4×4 Grid):**
  - Capture live DMX frames directly into SPIFFS presets (`512` channels + `64`-byte selective channel bitmask per slot).
  - Multi-scene layering by fixture group (e.g., Moving Heads, Spots, Front, Back, Effects) so independent zones can be combined without overwriting each other.
  - Configurable scene crossfade and smooth non-destructive blackout fade times, persisted in NVS.
- **Touchscreen HMI (LVGL 9 + EEZ Studio):** Scene tiles with custom colors, live Art-Net / local send toggle, Wi-Fi scanner & setup, fade sliders, brightness control, and IP QR code.
- **Built-in Web Interface (HTTP Port 80):** Fixture-group JSON viewer/editor with upload & download (`/api/groups`) and live log viewer (`/api/logs`).
- **Companion PC Bridge (`tools/sacn2artnet.py`):** Optional sACN (E1.31) to Art-Net v4 Unicast GUI bridge with Windows autostart helper for consoles that output sACN on regular LAN subnets.

## Architecture

`art2dmx` strictly pins real-time DMX/network tasks to **Core 0** and UI/storage/HTTP work to **Core 1** so display rendering or SPIFFS/NVS flash writes never stall DMX512 timing:

```mermaid
flowchart LR
    subgraph Net["Network (Wi-Fi / LAN)"]
        Console["Lighting Console<br/>(Art-Net v4 / sACN via bridge)"]
        Browser["Web Browser<br/>(HTTP :80)"]
    end

    subgraph Core0["ESP32 Core 0 — Real-Time"]
        Wifi["TaskWifiMgr"]
        ArtNet["TaskArtNet (Prio 4)<br/>UDP 6454 + Watchdog"]
        Scene["Scene Manager<br/>Failover • Layering • Crossfade"]
        DMX["TaskDmxOut (Prio 5)<br/>40 Hz / Phase-Locked DMX512"]
    end

    subgraph Core1["ESP32 Core 1 — HMI & Persistence"]
        LVGL["lvgl_port_task (Prio 3)<br/>LVGL 9 + EEZ UI"]
        Web["HTTP Web Server<br/>/api/groups • /api/logs"]
        Store["TaskStorage (Prio 1)<br/>Async NVS + SPIFFS"]
    end

    RS485["Galvanic-Isolated RS-485<br/>(e.g. Waveshare TTL TO RS485 (C))"]
    Fixtures["DMX512 Fixtures"]

    Console -- "ArtDmx / ArtPoll" --> ArtNet
    ArtNet --> Scene
    Scene --> DMX
    DMX -- "UART1 (250 kBd 8N2)" --> RS485
    RS485 -- "DMX512-A" --> Fixtures

    LVGL <--> Scene
    LVGL <--> Store
    LVGL <--> Wifi
    Browser <--> Web
    Web <--> Store
```

### Repository Layout

```text
art2dmx/
├── main/
│   ├── boards/
│   │   └── guition_4848s040/       # Board-specific pinout (board_config.h) & display/touch driver
│   ├── ui_480x480/                 # EEZ Studio generated LVGL 9 C code (480×480 layout)
│   ├── Kconfig.projbuild           # Board selection menu (CONFIG_ART2DMX_BOARD_*)
│   ├── artnet.c / dmx_engine.c     # Core 0 Art-Net v4 receiver & DMX512-A engine
│   ├── scene_manager.c             # State machine, selective bitmask layering & crossfader
│   ├── storage_service.c / groups  # Async NVS + SPIFFS persistence (/spiffs/groups.json, presets)
│   ├── wifi_manager.c / web_server # Wi-Fi STA/AP manager & port-80 HTTP server
│   └── ui_actions.c / ui_custom.c  # Custom C bindings outside generated EEZ UI folder
├── eez/
│   └── art2dmx_480x480/            # EEZ Studio project (LVGL 9.5+)
├── tools/                          # Optional sACN → Art-Net Unicast PC bridge
├── sdkconfig.defaults              # Shared ESP-IDF / LVGL / FreeRTOS defaults
└── sdkconfig.defaults.esp32s3      # ESP32-S3 / Guition 4848S040 target defaults
```

## Supported Hardware

### 1. Guition `ESP32-4848S040` (ESP32-S3, 4.0" 480×480) — *Active Target*

- **MCU:** `ESP32-S3-WROOM-1-N16R8` (240 MHz Dual-Core, 16 MB QIO Flash, 8 MB Octal PSRAM)
- **Display & Touch:** 4.0" 480×480 IPS (`ST7701S` 16-bit RGB565 + `GT911` I²C capacitive touch)
- **Variant:** Board without the rear AC relay shell (*ohne Bodenschale*), with factory 0 Ω jumpers `R25`–`R27` routing `GPIO 40`, `GPIO 2`, `GPIO 1` to the rear 2×4 header `H1`.

#### DMX512 RS-485 Wiring (`H1` → Transceiver)

Tested with a galvanic-isolated **Waveshare `TTL TO RS485 (C)`** (auto-direction) or a standard 3-wire `MAX485`:

| `H1` Rear Header | ESP32-S3 Pin | Signal | Waveshare `TTL TO RS485 (C)` | MAX485 |
| :--- | :--- | :--- | :--- | :--- |
| Pin 6 (`L1`) | `GPIO 40` | `UART1 TX` (`DMX_TX_PIN`) | **`RXD`** *(module TTL input!)* | `DI` |
| Pin 7 (`L2`) | `GPIO 2` | `DMX_DE_PIN` (always HIGH) | *(unused — auto-direction)* | `DE` + `/RE` |
| Pin 1 | `+5V` | Power | `VCC` | `VCC` |
| Pin 2 / 3 | `GND` | Ground | `GND` | `GND` |

> **Safety & Wiring Notes:**
> - **Galvanic isolation strongly recommended** for stage/venue DMX512 runs to prevent ground loops and protect the ESP32 and fixtures.
> - On Waveshare's `TTL TO RS485 (C)`, `RXD` is the module's TTL **input** (connect to ESP32 `TX` / `GPIO 40`) and `TXD` is its TTL output (leave unconnected for DMX output).

*(The multi-board layout under `main/boards/` and `main/ui_<res>/` is prepared to add larger ESP32-P4 MIPI-DSI touch displays in the same repository.)*

## Building & Flashing

### Prerequisites

- **ESP-IDF** `v6.2+` (tested with `v6.3`) — or open the repository in the included `.devcontainer`
- **EEZ Studio** *(optional, only needed if editing the GUI in `eez/art2dmx_480x480/art2dmx.eez-project`)*

### Build & Flash Commands

From an activated ESP-IDF shell (or prefixed with `/opt/esp/entrypoint.sh` inside the devcontainer):

```bash
# Build firmware (loads sdkconfig.defaults + sdkconfig.defaults.esp32s3 automatically)
idf.py build

# Flash via USB-UART (adjust port as needed)
idf.py -p /dev/ttyUSB0 flash

# Flash and attach serial monitor (exit with Ctrl+])
idf.py -p /dev/ttyUSB0 flash monitor
```

### Clean Rebuild / Board Configuration

```bash
# Open board & project configuration menu
idf.py menuconfig

# Full clean rebuild
idf.py fullclean && idf.py build

# Regenerate sdkconfig cleanly from defaults
rm -f sdkconfig && idf.py set-target esp32s3 && idf.py build
```

## Editing the GUI (EEZ Studio)

1. Open `eez/art2dmx_480x480/art2dmx.eez-project` in **EEZ Studio**.
2. Click **Build (`F7`)** — EEZ Studio generates C files into `main/ui_480x480/`.
3. Implement any newly declared EEZ Actions (`action_<name>`) in `main/ui_actions.c` and custom runtime bindings in `main/ui_custom.c`. Do not hand-edit files inside `main/ui_480x480/`.

## License & Third-Party Credits

This project is licensed under the **MIT License** — see [LICENSE](LICENSE) for details.

Built with:
- [ESP-IDF](https://github.com/espressif/esp-idf) (Apache-2.0)
- [LVGL](https://github.com/lvgl/lvgl) (MIT)
- [cJSON](https://github.com/DaveGamble/cJSON) (MIT)
- [EEZ Studio](https://www.envox.eu/studio/studio-introduction/) (MIT generated LVGL code)
