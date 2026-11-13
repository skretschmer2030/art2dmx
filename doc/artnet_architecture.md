# `artnet` Component Architecture (sACN / E1.31)

> [!NOTE]
> The component keeps its historical name `artnet` (`artnet.c/.h`, `TaskArtNet`, `ARTNET_EVENTS`, UI `ArtnetStatusLed/Label`, `device_config_t.artnet_universe`), but the wire protocol is **sACN / ANSI E1.31 (Streaming ACN)**.
> Reason: dot2 onPC only binds Art-Net to `2.x.x.x` / `10.x.x.x` adapters, while sACN works on the regular Fritz!Box DHCP network (`192.168.178.x`) used by both the PC and the ESP32.

## 1. Purpose & Scope

- Receives E1.31 data packets from MA Lighting **dot2 onPC** (or any sACN source) over Wi-Fi.
- Joins the multicast group of the configured universe (`239.255.<hi>.<lo>`, UDP `5568`); unicast to the ESP32 IP is accepted as well.
- Publishes the latest 512-channel DMX frame and status (source IP/name, priority, FPS, online/offline) to the **Blackboard**.
- Runs the heartbeat watchdog (`failover_timeout_ms`, default `1500 ms`) and emits `ARTNET_EVENTS`.

## 2. Design Principles & Core Pinning

| Component / Task | Core | Priority | Stack | Responsibility |
| :--- | :---: | :---: | :---: | :--- |
| `TaskDmxOut` | Core 0 | 5 | 4096 B | 40 Hz DMX512 output (reads Blackboard) |
| **`TaskArtNet`** | **Core 0** | **4** | **4096 B** | **sACN UDP 5568 RX, multicast join, Blackboard writer, watchdog** |
| `TaskWifiMgr` | Core 0 | 2 | 4096 B | Wi-Fi lifecycle (`WIFI_MGR_EVENTS`) |
| `lvgl_port_task` | Core 1 | 3 | — | LVGL UI rendering |
| `TaskStorage` | Core 1 | 1 | — | Async NVS + SPIFFS persistence |

- **Zero dynamic heap allocation** in the packet loop (static RX buffer + static Blackboard).
- **`SO_RCVTIMEO = 200 ms`** so the watchdog runs even without traffic.
- **`portMUX_TYPE` spinlock** for the Blackboard copies.

## 3. Lifecycle

```mermaid
stateDiagram-v2
    [*] --> IDLE : artnet_init()
    IDLE --> LISTENING_OFFLINE : WIFI_MGR_EVENT_CONNECTED (bind 5568, join 239.255.x.y)
    LISTENING_OFFLINE --> LIVE_ONLINE : Valid E1.31 data packet for universe
    LIVE_ONLINE --> LISTENING_OFFLINE : Watchdog timeout / Stream_Terminated / universe changed
    LISTENING_OFFLINE --> IDLE : WIFI_MGR_EVENT_DISCONNECTED / DISABLED (close socket)
    LIVE_ONLINE --> IDLE : WIFI_MGR_EVENT_DISCONNECTED / DISABLED (close socket)
```

## 4. E1.31 Packet Handling

| Offset | Field | Check |
| :--- | :--- | :--- |
| 0–3 | Preamble / Postamble | `0x0010` / `0x0000` |
| 4–15 | ACN Packet Identifier | `"ASC-E1.17\0\0\0"` |
| 18–21 | Root Vector | `0x00000004` (data). `0x00000008` (sync/discovery) is ignored |
| 40–43 | Framing Vector | `0x00000002` |
| 44–107 | Source Name | Stored in `artnet_status_t.source_name` |
| 108 | Priority | Stored (no multi-source merge yet) |
| 111 | Sequence | Out-of-order discard per E1.31 §6.7.2 (diff in `(-20, 0]`) |
| 112 | Options | Bit 7 Preview → ignore, Bit 6 Stream_Terminated → offline |
| 113–114 | Universe | Must equal configured universe (1..63999) |
| 117 / 118 | DMP Vector / Address Type | `0x02` / `0xA1` |
| 123–124 | Property Value Count | `1 + slots` (≤ 513) |
| 125 | START Code | Must be `0x00` |
| 126… | DMX slots | Copied into `s_dmx_universe` |

- dot2 universe *n* = sACN universe *n* (1-based, no offset like Art-Net).
- Per-packet debug logging can be switched off via `SACN_DEBUG_RX 0` in `artnet.c`.

## 5. Blackboard Data Model

### 5.1 DMX Channel Buffer
```c
static uint8_t s_dmx_universe[512];
```
- `artnet_get_dmx(uint8_t *out_dmx_512, bool *out_online)` — fast copy for `TaskDmxOut` / Scene Recorder.

### 5.2 Status Struct (`artnet_status_t`)
```c
typedef struct {
    uint16_t       dmx_len;
    uint16_t       universe;          // 1..63999
    uint8_t        sequence;
    uint8_t        priority;
    bool           online;
    bool           listening;
    int64_t        last_rx_us;
    uint32_t       rx_dmx_packets;
    uint32_t       rx_dropped_packets;
    uint32_t       fps;
    esp_ip4_addr_t source_ip;
    char           source_name[64];
} artnet_status_t;
```
- `artnet_get_status(artnet_status_t *out_status)` — copy for HMI / Diagnose.

## 6. ESP Event Bus (`ARTNET_EVENTS`)

| Event ID | Payload | Purpose |
| :--- | :--- | :--- |
| `ARTNET_EVENT_STARTED` | none | UDP 5568 bound and multicast group joined |
| `ARTNET_EVENT_STOPPED` | none | Socket closed (Wi-Fi down) |
| `ARTNET_EVENT_ONLINE` | `esp_ip4_addr_t source_ip` | First valid data packet |
| `ARTNET_EVENT_OFFLINE` | none | Watchdog timeout, Stream_Terminated, universe change or Wi-Fi down |

## 7. Public API (`main/artnet.h`)

```c
esp_err_t artnet_init(void);
esp_err_t artnet_set_universe(uint16_t universe_1_based);   // re-joins multicast group
esp_err_t artnet_set_failover_timeout(uint16_t timeout_ms);
void      artnet_get_status(artnet_status_t *out_status);
void      artnet_get_dmx(uint8_t *out_dmx_512, bool *out_online);
```

## 8. Verification with dot2 onPC

1. dot2 onPC: **Setup → Network Protocols → Network Protocol: sACN (Enabled)**, Universe 1 active as output.
2. ESP32 console shows `Joined sACN universe 1 (239.255.0.1)`, then `RX sACN from 192.168.178.183 ...` and `sACN ONLINE`.
3. Next step: wire `artnet_get_status()` / `ARTNET_EVENTS` into the Top bar and Diagnose screen.
