# Guition ESP32-4848S040 Hardware Documentation

## 1. Online Documentation & Schematics

- **Community Repo & Factory Package Mirror:**
  https://github.com/alaltitov/Guition-ESP32-S3-4848S040-DOCS
  *(Contains the factory `4.0inch_ESP32-4848S040` archive, PDF schematics, datasheet PDFs for the ST7701S & GT911, and PCB silkscreen layouts).*
- **openHASP Hardware Documentation (Pinout & Back Connectors):**
  https://www.openhasp.com/0.7.0/hardware/guition/esp32-4848s040/
- **ESPHome Configuration & Hardware Notes:**
  https://devices.esphome.io/devices/Guition-ESP32-4848S040

---

## 2. Connectors on the Back of the PCB

Because your board is the standalone display/MCU unit (*ohne Bodenschale*, without the rear AC-DC / relay enclosure), all rear connectors are directly accessible:

### A. 8-Pin Header `H1` (2×4, 2.54 mm / Board-to-Board Expansion Header)
Originally designed to plug into the optional rear power/relay module, this **2×4 (2.54 mm pitch)** female header exposes **+5V power** (direct 5 V rail) and **three raw 3.3V logic-level GPIOs (`GPIO40`, `GPIO2`, `GPIO1`)** alongside `UART0`.

Looking at the back of the PCB (`H1` in the bottom-right, USB-C on the left):

```text
  Left col       Right col
┌──────────────┬──────────────┐
│ GND          │ GND          │  ← Top
│ GPIO40 (L1)  │ RXD (GPIO44) │  ← 2nd row
│ GPIO2  (L2)  │ TXD (GPIO43) │  ← 3rd row
│ GPIO1  (L3)  │ 5V           │  ← Bottom
└──────────────┴──────────────┘
```

| Pin | Label | ESP32-S3 Pin | Signal Description |
| :-- | :---- | :----------- | :----------------- |
| **1** | `5V` | +5V Rail | 5V power input/output (connected to USB-C 5V rail) |
| **2** | `GND` | GND | Ground |
| **3** | `GND` | GND | Ground |
| **4** | `RX` | `GPIO 44` | `U0RXD` (Shared with onboard CH340C USB-Serial) |
| **5** | `TX` | `GPIO 43` | `U0TXD` (Shared with onboard CH340C USB-Serial) |
| **6** | `L1` | **`GPIO 40`** | General-purpose 3.3V GPIO (Relay 1 control when rear box is attached) |
| **7** | `L2` | **`GPIO 2`** | General-purpose 3.3V GPIO (Relay 2 control when rear box is attached) |
| **8** | `L3` | **`GPIO 1`** | General-purpose 3.3V GPIO (Relay 3 control when rear box is attached) |

> **Note on 0-Ohm Jumpers (`R21`–`R23` vs `R25`–`R27`):**
> By default from the factory, 0-ohm resistors **`R25`, `R26`, `R27`** are populated, routing **`GPIO 40`, `GPIO 2`, and `GPIO 1`** directly to pins **6 (`L1`), 7 (`L2`), and 8 (`L3`)** of this 8-pin header.
> *(If those 0-ohm resistors are moved to `R21`, `R22`, `R23`, those three GPIOs are instead routed to the onboard NS4168 I2S audio amplifier).*

---

### B. 4-Pin JST Connector (Serial / UART0 Header)
A 4-pin white JST header exposing power and UART0:

| Pin | Label | ESP32-S3 Pin | Signal Description |
| :-- | :---- | :----------- | :----------------- |
| **1** | `GND` | GND | Ground |
| **2** | `5V` | +5V Rail | 5V supply |
| **3** | `RX` | `GPIO 44` | `U0RXD` |
| **4** | `TX` | `GPIO 43` | `U0TXD` |

---

### C. 2-Pin Micro Connector (`SPEAK` / Speaker Output)
A 2-pin 1.25 mm pitch connector connected to the onboard **NS4168** mono Class-D I2S amplifier:

| Pin | Signal Description |
| :-- | :----------------- |
| **1** | Speaker Out `+` |
| **2** | Speaker Out `-` |

*(Requires moving 0-ohm jumpers from `R25–R27` to `R21–R23` to connect `GPIO 1` = BCLK, `GPIO 2` = LRCLK, `GPIO 40` = DIN to the NS4168).*

---

### D. MicroSD (TF) Card Slot
Uses SPI pins (can also be repurposed if no MicroSD card is inserted):
- **`CS`:** `GPIO 42`
- **`MOSI`:** `GPIO 47` *(shared with ST7701S 3-wire SPI startup SDA)*
- **`SCK`:** `GPIO 48` *(shared with ST7701S 3-wire SPI startup SCK)*
- **`MISO`:** `GPIO 41`

---

## 3. Complete ESP32-S3 GPIO Allocation Map

| Peripheral | Signal | GPIO | Notes |
| :--- | :--- | :--- | :--- |
| **ST7701S 3-Wire SPI** | `CS`, `SCK`, `SDA` | `39`, `48`, `47` | Only used during boot to configure ST7701S registers |
| **RGB565 Sync / Clock** | `HSYNC`, `VSYNC`, `DE`, `PCLK` | `16`, `17`, `18`, `21` | Continuous high-speed RGB DMA |
| **RGB565 Red (`R0..R4`)** | `R0`, `R1`, `R2`, `R3`, `R4` | `11`, `12`, `13`, `14`, `0` | 5-bit Red |
| **RGB565 Green (`G0..G5`)** | `G0`, `G1`, `G2`, `G3`, `G4`, `G5` | `8`, `20`, `3`, `46`, `9`, `10` | 6-bit Green |
| **RGB565 Blue (`B0..B4`)** | `B0`, `B1`, `B2`, `B3`, `B4` | `4`, `5`, `6`, `7`, `15` | 5-bit Blue |
| **Backlight** | `BL_C` | `38` | Active HIGH (LEDC PWM dimming supported) |
| **GT911 Touch (I2C)** | `SDA`, `SCL` | `19`, `45` | I2C address `0x5D` or `0x14` (`INT`/`RST` not wired to GPIO) |
| **Octal PSRAM & Flash** | Internal MSPI | `26`–`37` | **Strictly reserved** for 16 MB Flash & 8 MB OPI PSRAM |
| **USB-UART Bridge** | `U0TXD`, `U0RXD` | `43`, `44` | Connected to onboard CH340C (`/dev/ttyUSB0`) |
| **8-Pin Rear Header** | `L1`, `L2`, `L3` | **`40`, `2`, `1`** | **Free 3.3V GPIOs** — ideal for DMX512 (`UART1`/`UART2`) |
| **MicroSD Slot** | `MISO`, `CS` | **`41`, `42`** | Also usable as spare GPIOs if SD card is unused |

---

## 4. Verified Wiring for DMX512 (`art2dmx`)

### A. Waveshare `TTL TO RS485 (C)` (Galvanic-Isolated Auto-Direction Module)
The Waveshare `TTL TO RS485 (C)` has 4 TTL pins (`VCC`, `GND`, `TXD`, `RXD`) and 3 isolated RS-485 pins (`A+`, `B-`, `PE`) with automatic hardware direction control (no `DE`/`RE` pin required) and 3 onboard status LEDs (`PWR`, `T`, `R`).
**Important:** Waveshare labels `RXD` and `TXD` from the module's perspective (`RXD` = data received *by* the module from the MCU's `TX`; `TXD` = data transmitted *by* the module to the MCU's `RX`):

- **Pin 1 (`5V`, Row 4 right, via 3.3V/3.85V step-down)** → Waveshare `VCC` (`3.3V–5V` input)
- **Pin 2 or 3 (`GND`, Row 1 left/right)** → Waveshare `GND`
- **Pin 6 (`L1` / `GPIO 40`, Row 2 left)** → **Waveshare `RXD`** (`UART1 TX` input to the RS-485 transmitter!)
- **Waveshare `A+`** → DMX XLR Pin 3 (`Data +`)
- **Waveshare `B-`** → DMX XLR Pin 2 (`Data -`)
- **Waveshare `PE`** → DMX XLR Pin 1 (`Shield / Signal Common`)

### B. Standard 3-Wire RS-485 Transceiver (`MAX485` / `MAX3485` / `ADM2483`)
- **Pin 1 (`5V`)** → Transceiver `VCC` (for 5V MAX485 modules)
- **Pin 2 (`GND`)** → Transceiver `GND` & DMX Pin 1 (Shield/Common)
- **Pin 6 (`L1` / `GPIO 40`)** → `UART1 TX` (`DI` on MAX485)
- **Pin 7 (`L2` / `GPIO 2`)** → `DE` + `/RE` (driven permanently HIGH for transmit mode)
- **Pin 8 (`L3` / `GPIO 1`)** → Free GPIO (available for a 2nd DMX universe on `UART2` or RDM `RO` input)
