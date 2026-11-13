# `wifimanager` Component Architecture

## 1. Purpose & Scope

The `wifimanager` component manages the ESP32-S3 Wi-Fi lifecycle for **art2dmx**. Its primary goal is to keep Wi-Fi reliably connected in **STA** mode (with optional **AP / APSTA** fallback), perform non-blocking network scans for the Setup UI, persist credentials/settings via [`storage_service`](file:///workspaces/art2dmx/main/storage_service.h), and broadcast high-level connectivity events on the ESP-IDF `esp_event` bus.

---

## 2. Design Principles & Core Pinning

Following the project's multi-core real-time architecture:

| Component / Task | Core | Priority | Responsibility |
| :--- | :---: | :---: | :--- |
| `TaskDmxOut` | Core 0 | 5 | 40 Hz DMX512 output (never blocked) |
| `TaskArtNet` | Core 0 | 4 | UDP 6454 receiver & failover watchdog |
| **`TaskWifiMgr`** | **Core 0** | **2** | **Wi-Fi state machine, reconnect backoff, scan coordination** |
| `lvgl_port_task` | Core 1 | 3 | LVGL rendering (`display_lvgl_lock()`) |
| `TaskStorage` | Core 1 | 1 | Async NVS + SPIFFS persistence |

- **Single-writer state machine:** All `esp_wifi_*` calls and state transitions happen exclusively inside `TaskWifiMgr`.
- **Non-blocking callers:** UI callbacks (Core 1) and ESP-IDF `WIFI_EVENT` / `IP_EVENT` handlers never call `esp_wifi_*` directly; they post messages to `TaskWifiMgr`'s FreeRTOS queue.
- **No flash stalls on Core 0:** Credential updates are persisted asynchronously via `storage_save_device_config_async()` (executed by `TaskStorage` on Core 1).

---

## 3. State Machine

### 3.1 States (`wifi_mgr_state_t`)

| State | Description |
| :--- | :--- |
| `WIFI_MGR_STATE_DISABLED` | Wi-Fi radio stopped (`esp_wifi_stop()`). Idle until `WIFI_ENABLE`. |
| `WIFI_MGR_STATE_DISCONNECTED` | Wi-Fi started, not associated. Waits for `TRIGGER_CONNECT`, `TRIGGER_SCAN`, or reconnect backoff timer. |
| `WIFI_MGR_STATE_SCANNING` | Non-blocking `esp_wifi_scan_start()` in progress. |
| `WIFI_MGR_STATE_CONNECTING` | `esp_wifi_connect()` in progress, waiting for `GOT_IP` or `STA_DISCONNECTED`. |
| `WIFI_MGR_STATE_CONNECTED` | Associated with AP and valid IPv4 address obtained (`GOT_IP`). |
| `WIFI_MGR_STATE_AP_MODE` | SoftAP (or AP+STA) active for local fallback configuration. |

### 3.2 State Diagram

```mermaid
stateDiagram-v2
    [*] --> DISABLED : init (wifi_enabled == false)
    [*] --> DISCONNECTED : init (wifi_enabled == true)

    DISABLED --> DISCONNECTED : WIFI_ENABLE
    DISCONNECTED --> DISABLED : WIFI_DISABLE
    CONNECTING --> DISABLED : WIFI_DISABLE
    CONNECTED --> DISABLED : WIFI_DISABLE
    SCANNING --> DISABLED : WIFI_DISABLE
    AP_MODE --> DISABLED : WIFI_DISABLE

    DISCONNECTED --> CONNECTING : TRIGGER_CONNECT / auto-connect (credentials in NVS)
    DISCONNECTED --> SCANNING : TRIGGER_SCAN
    CONNECTED --> SCANNING : TRIGGER_SCAN
    CONNECTING --> SCANNING : TRIGGER_SCAN (abort connect first)

    SCANNING --> DISCONNECTED : EVT_SCAN_DONE (no pending connect)
    SCANNING --> CONNECTING : EVT_SCAN_DONE (resume/pending connect)

    CONNECTING --> CONNECTED : EVT_GOT_IP
    CONNECTING --> DISCONNECTED : EVT_STA_DISCONNECTED (start backoff timer)
    CONNECTED --> DISCONNECTED : EVT_STA_DISCONNECTED / EVT_LOST_IP (start backoff timer)

    DISCONNECTED --> CONNECTING : EVT_RECONNECT_TIMER
    DISCONNECTED --> AP_MODE : AP fallback / mode switch
```

---

## 4. Event Queue & Triggers

`TaskWifiMgr` reads from a FreeRTOS queue (`QueueHandle_t`, e.g., depth `16`) of `wifi_mgr_msg_t` items.

### 4.1 External Command Triggers (Public API)

| Trigger | Payload | Behavior |
| :--- | :--- | :--- |
| `WIFI_MGR_CMD_ENABLE` (`WIFI_ENABLE`) | — | Starts Wi-Fi driver (`esp_wifi_start()`), persists `wifi_enabled = true`, auto-connects if NVS has a non-empty SSID. |
| `WIFI_MGR_CMD_DISABLE` (`WIFI_DISABLE`) | — | Cancels reconnect timer, disconnects/stops Wi-Fi (`esp_wifi_stop()`), persists `wifi_enabled = false`, emits `WIFI_MGR_EVENT_DISABLED`. |
| `WIFI_MGR_CMD_TRIGGER_SCAN` (`TRIGGER_SCAN`) | — | Starts non-blocking active/passive scan (`esp_wifi_scan_start(..., false)`). If currently `CONNECTING`, disconnects first and remembers to resume connecting after `EVT_SCAN_DONE`. |
| `WIFI_MGR_CMD_TRIGGER_CONNECT` (`TRIGGER_CONNECT`) | `ssid[33]`, `password[65]`, `save_to_nvs` | Updates `wifi_config_t`, optionally persists via `storage_save_device_config_async()`, resets backoff, and initiates `esp_wifi_connect()`. |
| `WIFI_MGR_CMD_SET_MODE` | `WIFI_MODE_STA` / `WIFI_MODE_AP` / `WIFI_MODE_APSTA` | Switches operating mode and restarts/reconfigures Wi-Fi cleanly. |

### 4.2 Internal System Triggers (from `esp_event` & Timers)

Registered `WIFI_EVENT` and `IP_EVENT` callbacks convert ESP-IDF events into queue messages so all logic stays serialized in `TaskWifiMgr`:

- `WIFI_MGR_INT_STA_START` (`WIFI_EVENT_STA_START`)
- `WIFI_MGR_INT_STA_CONNECTED` (`WIFI_EVENT_STA_CONNECTED`)
- `WIFI_MGR_INT_STA_DISCONNECTED` (`WIFI_EVENT_STA_DISCONNECTED` + `reason`)
- `WIFI_MGR_INT_GOT_IP` (`IP_EVENT_STA_GOT_IP` + IPv4 address)
- `WIFI_MGR_INT_LOST_IP` (`IP_EVENT_STA_LOST_IP`)
- `WIFI_MGR_INT_SCAN_DONE` (`WIFI_EVENT_SCAN_DONE`)
- `WIFI_MGR_INT_RECONNECT_TIMER` (one-shot `esp_timer` / `xTimer` expiry)

---

## 5. ESP Event Bus (`WIFI_MGR_EVENTS`)

`wifimanager` declares its own event base on the default ESP event loop (`esp_event_loop_create_default()`):

```c
ESP_EVENT_DECLARE_BASE(WIFI_MGR_EVENTS);
```

### Emitted Events

| Event ID | Event Data Struct | Consumers |
| :--- | :--- | :--- |
| `WIFI_MGR_EVENT_ENABLED` | none | UI (`WiFi Enabled` switch sync) |
| `WIFI_MGR_EVENT_DISABLED` | none | UI, `TaskArtNet` (pause/idle) |
| `WIFI_MGR_EVENT_SCAN_STARTED` | none | UI (show `setup_wifi_scanning_spinner_container`) |
| `WIFI_MGR_EVENT_SCAN_DONE` | `uint16_t ap_count` (lightweight count; list retrieved via getter) | UI (calls `wifi_manager_get_scan_results()`, populates `setup_wifi_ssid_drop_down`, hides spinner) |
| `WIFI_MGR_EVENT_CONNECTING` | `ssid[33]` | UI status indicator |
| `WIFI_MGR_EVENT_CONNECTED` | `wifi_mgr_ip_info_t` (IP, netmask, gw, SSID, RSSI) | `TaskArtNet` (bind UDP 6454), UI status |
| `WIFI_MGR_EVENT_DISCONNECTED` | `reason`, `will_retry` | `TaskArtNet`, UI status |
| `WIFI_MGR_EVENT_AP_STARTED` | `ssid[33]`, `ip` | UI / provisioning info |
| `WIFI_MGR_EVENT_AP_STOPPED` | none | UI |

---

## 6. Scan Result Storage (MVC Model)

To avoid copying large AP lists through `esp_event_post()` or using dynamic heap allocations, `wifimanager` acts as the **Model** for scan results:

- **Internal Storage:** A fixed-size static array `wifi_mgr_ap_info_t s_ap_list[WIFI_MGR_MAX_SCAN_APS]` (e.g., `20` entries) + `uint16_t s_ap_count`, protected by a FreeRTOS mutex (`SemaphoreHandle_t`).
- **Update on `EVT_SCAN_DONE`:** `TaskWifiMgr` fetches records via `esp_wifi_scan_get_ap_records()`, deduplicates by SSID (keeping the strongest RSSI), sorts descending by RSSI, writes `s_ap_list` under the mutex, and posts `WIFI_MGR_EVENT_SCAN_DONE` with only `uint16_t ap_count`.
- **Thread-Safe Getter:** View/Controller code calls `wifi_manager_get_scan_results(out_aps, max_aps, &out_count)` to copy a snapshot under the mutex into a caller-provided buffer (matching `storage_get_device_config()`).

---

## 7. Reconnection & Keep-Alive Strategy

To keep Wi-Fi up and running without hammering the radio or blocking other tasks:

1. **Exponential Backoff:** On `WIFI_MGR_INT_STA_DISCONNECTED` (when `wifi_enabled == true` and not user-initiated), schedule a one-shot reconnect timer:
   - Delays: `1 s → 2 s → 5 s → 10 s → 30 s` (capped at `30 s`).
   - Reset backoff counter to `0` upon `WIFI_MGR_INT_GOT_IP`.
2. **Auth Failure Handling:** If disconnect reason indicates bad password (`WIFI_REASON_AUTH_FAIL` / `WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT`), continue slower retry or notify UI via `WIFI_MGR_EVENT_DISCONNECTED` so the user knows credentials may be wrong.
3. **Power Save:** Disable Wi-Fi modem sleep (`esp_wifi_set_ps(WIFI_PS_NONE)`) for low-latency Art-Net UDP reception (since the panel is mains/5V powered).

---

## 8. NVS & `storage_service` Integration

[`device_config_t`](file:///workspaces/art2dmx/main/storage_service.h#L33-L43) already stores `wifi_ssid[33]` and `wifi_password[65]`. To persist the enabled state and mode:

- Add to `device_config_t`:
  - `bool wifi_enabled;` (default `true` or `false` on factory reset)
  - `uint8_t wifi_mode;` (`STA` / `AP` / `APSTA`, default `STA`)
- On `wifi_manager_init()`:
  - Read `storage_get_device_config(&cfg)` (NVS is already initialized by `storage_service_init()`).
  - If `cfg.wifi_enabled` is `true`, transition to `DISCONNECTED` and auto-connect if `cfg.wifi_ssid[0] != '\0'`.
- On `WIFI_MGR_CMD_TRIGGER_CONNECT` (with `save_to_nvs = true`) or `WIFI_MGR_CMD_ENABLE` / `DISABLE`:
  - Update `device_config_t` and call `storage_save_device_config_async(&cfg)`.

---

## 9. Proposed Public API (`main/wifi_manager.h`)

```c
#define WIFI_MGR_MAX_SCAN_APS 20

typedef struct {
    char     ssid[33];
    int8_t   rssi;
    uint8_t  authmode;     // wifi_auth_mode_t
    bool     is_connected; // true if this AP is the currently connected SSID
} wifi_mgr_ap_info_t;

esp_err_t wifi_manager_init(void);

esp_err_t wifi_manager_enable(void);
esp_err_t wifi_manager_disable(void);
esp_err_t wifi_manager_trigger_scan(void);
esp_err_t wifi_manager_connect(const char *ssid, const char *password, bool save_to_nvs);

wifi_mgr_state_t wifi_manager_get_state(void);
esp_err_t wifi_manager_get_connected_ssid(char *out_ssid, size_t max_len);
esp_err_t wifi_manager_get_scan_results(wifi_mgr_ap_info_t *out_aps,
                                        uint16_t max_aps,
                                        uint16_t *out_count);
```

---

## 10. UI Integration Plan (`Setup -> Wifi` Tab)

- **Tab activated (`SetupTabView` `VALUE_CHANGED`) / `ReScanBtn` (`CLICKED`):**
  - `action_setup_wifi_trigger_scan()` calls `wifi_manager_trigger_scan()`.
  - `WIFI_MGR_EVENT_SCAN_STARTED` shows `objects.setup_wifi_scanning_spinner_container`.
  - `WIFI_MGR_EVENT_SCAN_DONE` dispatches to LVGL, calls `wifi_manager_get_scan_results()` to populate `objects.setup_wifi_ssid_drop_down`, pre-selects the entry where `is_connected == true` (or the saved NVS SSID if disconnected), and hides the spinner.
- **`Connect` button (`SetupWifiConnectBtn`):**
  - Uses the dropdown's selected index (`lv_dropdown_get_selected()`) to look up the raw `ssid` from the UI's cached scan list (so any display prefix/marker like `* ` doesn't corrupt the SSID), reads `objects.setup_wifi_passwd_text`, and calls `wifi_manager_connect(ssid, password, true)`.
- **`WiFi Enabled` switch:**
  - Calls `wifi_manager_enable()` or `wifi_manager_disable()`.
- **Thread safety:** UI updates triggered by `WIFI_MGR_EVENTS` run on `sys_evt` task, so they must either use `lv_async_call()` or acquire `display_lvgl_lock()` before touching LVGL objects.
