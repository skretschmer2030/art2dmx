# `dmx_engine` Component Architecture (`TaskDmxOut`)

## 1. Purpose & Scope

`dmx_engine` drives the **40 Hz DMX512-A** physical output on `UART_NUM_1` (connected to a **Waveshare TTL-to-RS485** auto-direction transceiver, or a **MAX485**, on the rear 2×4 `H1` header):

- Configures `GPIO 2` (`DE`) permanently HIGH (optional — only needed if using a manual-DE transceiver like a bare MAX485; left unconnected on the Waveshare auto-direction module).
- Generates compliant DMX512-A **Break (100 µs)** and **Mark-After-Break (12 µs)** on `GPIO 40` (`TXD`) using hardware line inversion (`uart_set_line_inverse`).
- Pulls the latest 512-channel frame directly from `scene_manager_render_frame()` every **25 ms (40 Hz)** — handling live sACN passthrough, standalone scene recall, masked crossfades, and blackout seamlessly.

---

## 2. Hardware Pinout (Rear 2×4 Header `H1` → Waveshare TTL-to-RS485)

Looking at the back of the PCB (`H1` in the bottom-right, USB-C on the left):

```text
  Left col       Right col
┌──────────────┬──────────────┐
│ GND          │ GND          │  ← Top
│ GPIO40 (TX)  │ RXD (GPIO44) │  ← 2nd row
│ GPIO2  (DE)  │ TXD (GPIO43) │  ← 3rd row
│ GPIO1  (L3)  │ 5V           │  ← Bottom
└──────────────┴──────────────┘
```

| `H1` Position | ESP32-S3 GPIO | Waveshare TTL-to-RS485 | Function |
| :--- | :--- | :--- | :--- |
| Bottom-right | `+5V` | `VCC` | Transceiver power (direct 5 V rail) |
| Top-left / Top-right | `GND` | `GND` | Reference ground |
| Left col, 2nd from top | **`GPIO 40`** | `TXD` | `UART_NUM_1` TX (250 kBd, 8N2) |
| Left col, 3rd from top | **`GPIO 2`** | *(not connected)* | Optional `DE` HIGH (unused on auto-direction Waveshare) |

> [!IMPORTANT]
> `UART_NUM_0` (`GPIO 43`/`44`) remains untouched for USB-Serial flashing and logging.

---

## 3. Core Pinning & Timing Budget

| Task | Core | Priority | Stack | Period |
| :--- | :---: | :---: | :---: | :--- |
| **`TaskDmxOut`** | **Core 0** | **5 (Realtime)** | **4096 B** | **25 ms (40 Hz) via `vTaskDelayUntil()`** |

- **Zero Dynamic Heap Allocation:** Uses a single static `s_tx_frame[513]` buffer (`s_tx_frame[0] = 0x00` Start Code, `s_tx_frame[1..512]` DMX slots 1..512).
- **No `dmx_mutex` Contention:** `TaskDmxOut` owns `s_tx_frame` exclusively and calls `scene_manager_render_frame(&s_tx_frame[1])` once per frame.

### Frame Timing (25.0 ms Cycle = 40.0 Hz)
1. **Compose Frame (~10–30 µs):** `scene_manager_render_frame(&s_tx_frame[1])`.
2. **Break (100 µs):** `uart_set_line_inverse(UART_NUM_1, UART_SIGNAL_TXD_INV)` → `esp_rom_delay_us(100)`.
3. **MAB (12 µs):** `uart_set_line_inverse(UART_NUM_1, UART_SIGNAL_INV_DISABLE)` → `esp_rom_delay_us(12)`.
4. **Payload (22.57 ms):** 513 bytes × 11 bits (1 start + 8 data + 2 stop) @ 250,000 bps = `22.572 ms`.
   - `uart_write_bytes(UART_NUM_1, s_tx_frame, 513)`
   - `uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(25))` — ensures the UART shift register is completely idle before the next Break.
5. **Inter-Frame Idle (~2.3 ms):** `vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(25))` aligns the next frame cleanly to 40 Hz.

### DMX512-A Waveform & Timing Diagram (250 kbps, 4 µs/bit)

```text
DE (GPIO 2)   ─────────────────────────────────────────────────────────────── (HIGH = TX)

TX (GPIO 40)  ────┐          ┌───┐   ┌─────────┬─────────┬───...───┬─────────┬──────
                  │  BREAK   │MAB│ S │  SC     │  Ch 1   │         │ Ch 512  │ IDLE
                  └──────────┘   └───┴─────────┴─────────┴───...───┴─────────┘
                  |<─100 us─>|<12us>| |<─44 us─>|<─44 us─>|         |<─44 us─>|
                                     ▲
                                     └─ Start bit (LOW 4 us) + 8 Data + 2 Stop (HIGH 8 us)
                  |<─────────────────────────── 25.0 ms (40 Hz) ───────────────────────>|
```

- **BREAK (100 µs LOW, spec ≥ 88 µs):** Signals the start of a new DMX512 packet so all receivers reset their slot counter to 0.
- **MAB — Mark-After-Break (12 µs HIGH, spec ≥ 8 µs):** Brief HIGH recovery pulse between the Break and the first Start bit so receivers recognize the falling edge of Slot 0.
- **SC — Start Code (`0x00`, 44 µs):** Slot 0 of every DMX frame; `0x00` identifies standard 8-bit dimmer/fixture channel data (Slots 1–512).

---

## 4. UART1 Configuration (`ESP-IDF v6.2`)

- `baud_rate = 250000`, `data_bits = UART_DATA_8_BITS`, `parity = UART_PARITY_DISABLE`, `stop_bits = UART_STOP_BITS_2`, `flow_ctrl = UART_HW_FLOWCTRL_DISABLE`, `source_clk = UART_SCLK_DEFAULT`.
- `uart_driver_install(UART_NUM_1, 256, 1024, 0, NULL, 0)` (ESP-IDF requires RX buffer > 128 B FIFO even when RX is unused; TX ring buffer 1024 B holds the full 513-byte frame).
- Required `main/CMakeLists.txt` addition: `esp_driver_uart` in `REQUIRES`.

---

## 5. Proposed Public API (`main/dmx_engine.h`)

```c
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t dmx_engine_init(void);
uint32_t  dmx_engine_get_frame_count(void);
bool      dmx_engine_is_running(void);
```

## 6. Startup Order (`main/main.c`)

`storage_service_init()` → `wifi_manager_init()` → `artnet_init()` → `scene_manager_init()` → **`dmx_engine_init()`** → `display_lvgl_init()`.

## 7. Verification Plan

1. **Before MAX485 arrives:** Multimeter on `L2` (`GPIO 2`) reads steady `3.3 V`; `L1` (`GPIO 40`) shows ~`3.0–3.3 V` average / oscilloscope shows 100 µs LOW Break + 12 µs HIGH MAB + 250 kBd data every 25 ms.
2. **With MAX485 + DMX fixture:** Moving faders in **dot2 onPC** (sACN) or tapping/fading scenes on the touchscreen drives the fixture smoothly at 40 Hz, and **Blackout** zeroes all 512 channels immediately.
