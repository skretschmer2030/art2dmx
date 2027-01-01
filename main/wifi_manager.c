// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "wifi_manager.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "storage_service.h"

ESP_EVENT_DEFINE_BASE(WIFI_MGR_EVENTS);

static const char *TAG = "wifi_mgr";

#define WIFI_MGR_QUEUE_LEN      16
#define WIFI_MGR_TASK_STACK     4096
#define WIFI_MGR_TASK_PRIO      2
#define WIFI_MGR_TASK_CORE      0
#define WIFI_MGR_SCAN_RAW_MAX   32

#define WIFI_MGR_AP_DEFAULT_SSID "art2dmx-setup"
#define WIFI_MGR_AP_DEFAULT_PASS "art2dmx123"

typedef enum {
    MSG_CMD_ENABLE = 1,
    MSG_CMD_DISABLE,
    MSG_CMD_TRIGGER_SCAN,
    MSG_CMD_TRIGGER_CONNECT,
    MSG_CMD_SET_MODE,
    MSG_INT_STA_START,
    MSG_INT_STA_CONNECTED,
    MSG_INT_STA_DISCONNECTED,
    MSG_INT_GOT_IP,
    MSG_INT_LOST_IP,
    MSG_INT_SCAN_DONE,
    MSG_INT_AP_START,
    MSG_INT_AP_STOP,
    MSG_INT_RECONNECT_TIMER,
} wifi_mgr_msg_type_t;

typedef struct {
    wifi_mgr_msg_type_t type;
    union {
        struct {
            char ssid[33];
            char password[65];
            bool save_to_nvs;
        } connect;
        wifi_mgr_mode_t mode;
        uint8_t disconnect_reason;
        wifi_mgr_ip_info_t ip_info;
    } data;
} wifi_mgr_msg_t;

static const uint32_t s_backoff_ms[] = { 1000, 2000, 5000, 10000, 30000 };
#define BACKOFF_STEPS (sizeof(s_backoff_ms) / sizeof(s_backoff_ms[0]))

static QueueHandle_t      s_cmd_queue     = NULL;
static SemaphoreHandle_t  s_state_mutex   = NULL;
static esp_timer_handle_t s_reconn_timer  = NULL;
static esp_netif_t       *s_sta_netif     = NULL;
static esp_netif_t       *s_ap_netif      = NULL;

static wifi_mgr_state_t   s_state         = WIFI_MGR_STATE_DISABLED;
static wifi_mgr_mode_t    s_mode          = WIFI_MGR_MODE_STA;
static bool               s_wifi_enabled  = false;
static bool               s_is_connected  = false;
static bool               s_user_disconnect = false;
static bool               s_pending_connect_after_scan = false;
static uint8_t            s_backoff_idx   = 0;

static char               s_target_ssid[33];
static char               s_target_pass[65];
static char               s_connected_ssid[33];
static wifi_mgr_ip_info_t s_ip_info;

static wifi_mgr_ap_info_t s_ap_list[WIFI_MGR_MAX_SCAN_APS];
static uint16_t           s_ap_count = 0;

/* --------------------------------------------------------------------------
 * Helpers
 * -------------------------------------------------------------------------- */

static void set_state(wifi_mgr_state_t new_state)
{
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_state = new_state;
    xSemaphoreGive(s_state_mutex);
}

static void stop_reconnect_timer(void)
{
    if (s_reconn_timer && esp_timer_is_active(s_reconn_timer)) {
        esp_timer_stop(s_reconn_timer);
    }
}

static void schedule_reconnect_timer(void)
{
    if (!s_reconn_timer || !s_wifi_enabled) {
        return;
    }
    stop_reconnect_timer();

    uint32_t delay_ms = s_backoff_ms[s_backoff_idx < BACKOFF_STEPS ? s_backoff_idx : (BACKOFF_STEPS - 1)];
    if (s_backoff_idx + 1 < BACKOFF_STEPS) {
        s_backoff_idx++;
    }
    ESP_LOGI(TAG, "Scheduling reconnect in %u ms", (unsigned)delay_ms);
    esp_timer_start_once(s_reconn_timer, (uint64_t)delay_ms * 1000ULL);
}

static void post_msg(const wifi_mgr_msg_t *msg)
{
    if (s_cmd_queue) {
        if (xQueueSend(s_cmd_queue, msg, pdMS_TO_TICKS(50)) != pdTRUE) {
            ESP_LOGW(TAG, "Command queue full, dropping msg type=%d", (int)msg->type);
        }
    }
}

static void reconnect_timer_cb(void *arg)
{
    (void)arg;
    wifi_mgr_msg_t msg = { .type = MSG_INT_RECONNECT_TIMER };
    post_msg(&msg);
}

static wifi_mode_t to_esp_wifi_mode(wifi_mgr_mode_t mode)
{
    switch (mode) {
        case WIFI_MGR_MODE_AP:    return WIFI_MODE_AP;
        case WIFI_MGR_MODE_APSTA: return WIFI_MODE_APSTA;
        case WIFI_MGR_MODE_STA:
        default:                  return WIFI_MODE_STA;
    }
}

static void configure_ap_defaults(void)
{
    wifi_config_t ap_cfg = { 0 };
    strlcpy((char *)ap_cfg.ap.ssid, WIFI_MGR_AP_DEFAULT_SSID, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid_len = (uint8_t)strlen(WIFI_MGR_AP_DEFAULT_SSID);
    strlcpy((char *)ap_cfg.ap.password, WIFI_MGR_AP_DEFAULT_PASS, sizeof(ap_cfg.ap.password));
    ap_cfg.ap.channel = 1;
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
}

static void start_sta_connect(void)
{
    if (s_target_ssid[0] == '\0') {
        ESP_LOGI(TAG, "No target SSID configured; staying disconnected");
        set_state(WIFI_MGR_STATE_DISCONNECTED);
        return;
    }

    wifi_config_t sta_cfg = { 0 };
    strlcpy((char *)sta_cfg.sta.ssid, s_target_ssid, sizeof(sta_cfg.sta.ssid));
    strlcpy((char *)sta_cfg.sta.password, s_target_pass, sizeof(sta_cfg.sta.password));
    sta_cfg.sta.threshold.authmode = (s_target_pass[0] != '\0') ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    sta_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    sta_cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_config failed: %s", esp_err_to_name(err));
        set_state(WIFI_MGR_STATE_DISCONNECTED);
        return;
    }

    s_user_disconnect = false;
    set_state(WIFI_MGR_STATE_CONNECTING);
    esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_CONNECTING, s_target_ssid, sizeof(s_target_ssid), 0);

    err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
        set_state(WIFI_MGR_STATE_DISCONNECTED);
        schedule_reconnect_timer();
    } else {
        /* Guard against cold-boot connect attempts that stall without GOT_IP or DISCONNECTED */
        stop_reconnect_timer();
        esp_timer_start_once(s_reconn_timer, 8000ULL * 1000ULL);
    }
}

static void process_scan_results(void)
{
    static wifi_ap_record_t raw_aps[WIFI_MGR_SCAN_RAW_MAX];
    uint16_t raw_count = WIFI_MGR_SCAN_RAW_MAX;

    if (esp_wifi_scan_get_ap_records(&raw_count, raw_aps) != ESP_OK) {
        raw_count = 0;
    }

    // Build deduplicated list keeping strongest RSSI per SSID
    wifi_mgr_ap_info_t dedup[WIFI_MGR_MAX_SCAN_APS];
    uint16_t dedup_count = 0;

    for (uint16_t i = 0; i < raw_count; i++) {
        if (raw_aps[i].ssid[0] == '\0') {
            continue; // skip hidden SSIDs
        }
        const char *ssid = (const char *)raw_aps[i].ssid;
        int found = -1;
        for (uint16_t j = 0; j < dedup_count; j++) {
            if (strncmp(dedup[j].ssid, ssid, sizeof(dedup[j].ssid)) == 0) {
                found = (int)j;
                break;
            }
        }
        if (found >= 0) {
            if (raw_aps[i].rssi > dedup[found].rssi) {
                dedup[found].rssi = raw_aps[i].rssi;
                dedup[found].authmode = (uint8_t)raw_aps[i].authmode;
            }
        } else if (dedup_count < WIFI_MGR_MAX_SCAN_APS) {
            memset(&dedup[dedup_count], 0, sizeof(wifi_mgr_ap_info_t));
            strlcpy(dedup[dedup_count].ssid, ssid, sizeof(dedup[dedup_count].ssid));
            dedup[dedup_count].rssi = raw_aps[i].rssi;
            dedup[dedup_count].authmode = (uint8_t)raw_aps[i].authmode;
            dedup[dedup_count].is_connected =
                (s_is_connected && strcmp(dedup[dedup_count].ssid, s_connected_ssid) == 0);
            dedup_count++;
        }
    }

    // Sort descending by RSSI
    for (uint16_t i = 0; i + 1 < dedup_count; i++) {
        for (uint16_t j = i + 1; j < dedup_count; j++) {
            if (dedup[j].rssi > dedup[i].rssi) {
                wifi_mgr_ap_info_t tmp = dedup[i];
                dedup[i] = dedup[j];
                dedup[j] = tmp;
            }
        }
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    memcpy(s_ap_list, dedup, dedup_count * sizeof(wifi_mgr_ap_info_t));
    s_ap_count = dedup_count;
    xSemaphoreGive(s_state_mutex);

    ESP_LOGI(TAG, "Scan complete: %u unique APs", (unsigned)dedup_count);
    esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_SCAN_DONE, &dedup_count, sizeof(dedup_count), 0);
}

/* --------------------------------------------------------------------------
 * ESP-IDF Event Handler (runs on sys_evt, forwards to TaskWifiMgr queue)
 * -------------------------------------------------------------------------- */

static void esp_wifi_ip_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    wifi_mgr_msg_t msg = { 0 };

    if (base == WIFI_EVENT) {
        switch (id) {
            case WIFI_EVENT_STA_START:
                msg.type = MSG_INT_STA_START;
                post_msg(&msg);
                break;
            case WIFI_EVENT_STA_CONNECTED:
                msg.type = MSG_INT_STA_CONNECTED;
                post_msg(&msg);
                break;
            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
                msg.type = MSG_INT_STA_DISCONNECTED;
                msg.data.disconnect_reason = ev ? ev->reason : 0;
                post_msg(&msg);
                break;
            }
            case WIFI_EVENT_SCAN_DONE:
                msg.type = MSG_INT_SCAN_DONE;
                post_msg(&msg);
                break;
            case WIFI_EVENT_AP_START:
                msg.type = MSG_INT_AP_START;
                post_msg(&msg);
                break;
            case WIFI_EVENT_AP_STOP:
                msg.type = MSG_INT_AP_STOP;
                post_msg(&msg);
                break;
            default:
                break;
        }
    } else if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP) {
            ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
            msg.type = MSG_INT_GOT_IP;
            if (ev) {
                msg.data.ip_info.ip = ev->ip_info.ip;
                msg.data.ip_info.netmask = ev->ip_info.netmask;
                msg.data.ip_info.gw = ev->ip_info.gw;
            }
            post_msg(&msg);
        } else if (id == IP_EVENT_STA_LOST_IP) {
            msg.type = MSG_INT_LOST_IP;
            post_msg(&msg);
        }
    }
}

/* --------------------------------------------------------------------------
 * TaskWifiMgr (Core 0)
 * -------------------------------------------------------------------------- */

static void task_wifi_manager(void *arg)
{
    (void)arg;
    wifi_mgr_msg_t msg;

    while (xQueueReceive(s_cmd_queue, &msg, portMAX_DELAY) == pdTRUE) {
        switch (msg.type) {
            case MSG_CMD_ENABLE: {
                if (s_wifi_enabled) {
                    break;
                }
                s_wifi_enabled = true;
                s_backoff_idx = 0;

                device_config_t cfg;
                storage_get_device_config(&cfg);
                cfg.wifi_enabled = true;
                storage_save_device_config_async(&cfg);

                esp_wifi_set_mode(to_esp_wifi_mode(s_mode));
                if (s_mode == WIFI_MGR_MODE_AP || s_mode == WIFI_MGR_MODE_APSTA) {
                    configure_ap_defaults();
                }
                if (esp_wifi_start() == ESP_OK) {
                    esp_wifi_set_ps(WIFI_PS_NONE);
                    set_state(s_mode == WIFI_MGR_MODE_AP ? WIFI_MGR_STATE_AP_MODE : WIFI_MGR_STATE_DISCONNECTED);
                    esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_ENABLED, NULL, 0, 0);
                } else {
                    s_wifi_enabled = false;
                }
                break;
            }

            case MSG_CMD_DISABLE: {
                stop_reconnect_timer();
                s_wifi_enabled = false;
                s_is_connected = false;
                s_user_disconnect = true;
                s_pending_connect_after_scan = false;

                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_connected_ssid[0] = '\0';
                memset(&s_ip_info, 0, sizeof(s_ip_info));
                xSemaphoreGive(s_state_mutex);

                device_config_t cfg;
                storage_get_device_config(&cfg);
                cfg.wifi_enabled = false;
                storage_save_device_config_async(&cfg);

                esp_wifi_scan_stop();
                esp_wifi_disconnect();
                esp_wifi_stop();
                set_state(WIFI_MGR_STATE_DISABLED);
                esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_DISABLED, NULL, 0, 0);
                break;
            }

            case MSG_CMD_TRIGGER_SCAN: {
                if (!s_wifi_enabled || s_state == WIFI_MGR_STATE_DISABLED) {
                    ESP_LOGW(TAG, "Scan ignored: Wi-Fi is disabled");
                    break;
                }
                if (s_state == WIFI_MGR_STATE_SCANNING) {
                    break;
                }
                if (s_state == WIFI_MGR_STATE_CONNECTING) {
                    s_pending_connect_after_scan = true;
                    s_user_disconnect = true;
                    esp_wifi_disconnect();
                }

                wifi_scan_config_t scan_cfg = {
                    .show_hidden = false,
                    .scan_type = WIFI_SCAN_TYPE_ACTIVE,
                };
                esp_err_t err = esp_wifi_scan_start(&scan_cfg, false);
                if (err == ESP_OK) {
                    set_state(WIFI_MGR_STATE_SCANNING);
                    esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_SCAN_STARTED, NULL, 0, 0);
                } else {
                    ESP_LOGE(TAG, "esp_wifi_scan_start failed: %s", esp_err_to_name(err));
                }
                break;
            }

            case MSG_CMD_TRIGGER_CONNECT: {
                stop_reconnect_timer();
                strlcpy(s_target_ssid, msg.data.connect.ssid, sizeof(s_target_ssid));
                strlcpy(s_target_pass, msg.data.connect.password, sizeof(s_target_pass));
                s_backoff_idx = 0;

                if (msg.data.connect.save_to_nvs) {
                    device_config_t cfg;
                    storage_get_device_config(&cfg);
                    strlcpy(cfg.wifi_ssid, s_target_ssid, sizeof(cfg.wifi_ssid));
                    strlcpy(cfg.wifi_password, s_target_pass, sizeof(cfg.wifi_password));
                    cfg.wifi_enabled = true;
                    storage_save_device_config_async(&cfg);
                }

                if (!s_wifi_enabled) {
                    s_wifi_enabled = true;
                    esp_wifi_set_mode(to_esp_wifi_mode(s_mode));
                    esp_wifi_start();
                    esp_wifi_set_ps(WIFI_PS_NONE);
                    esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_ENABLED, NULL, 0, 0);
                }

                if (s_state == WIFI_MGR_STATE_SCANNING) {
                    s_pending_connect_after_scan = true;
                    break;
                }

                if (s_is_connected || s_state == WIFI_MGR_STATE_CONNECTING) {
                    s_user_disconnect = true;
                    esp_wifi_disconnect();
                }
                s_is_connected = false;
                start_sta_connect();
                break;
            }

            case MSG_CMD_SET_MODE: {
                s_mode = msg.data.mode;
                device_config_t cfg;
                storage_get_device_config(&cfg);
                cfg.wifi_mode = (uint8_t)s_mode;
                storage_save_device_config_async(&cfg);

                if (s_wifi_enabled) {
                    esp_wifi_set_mode(to_esp_wifi_mode(s_mode));
                    if (s_mode == WIFI_MGR_MODE_AP || s_mode == WIFI_MGR_MODE_APSTA) {
                        configure_ap_defaults();
                    }
                    if (s_mode == WIFI_MGR_MODE_AP) {
                        set_state(WIFI_MGR_STATE_AP_MODE);
                    }
                }
                break;
            }

            case MSG_INT_STA_START: {
                if (s_wifi_enabled && (s_mode == WIFI_MGR_MODE_STA || s_mode == WIFI_MGR_MODE_APSTA)) {
                    start_sta_connect();
                }
                break;
            }

            case MSG_INT_STA_CONNECTED: {
                ESP_LOGI(TAG, "Associated with AP '%s', waiting for IP", s_target_ssid);
                break;
            }

            case MSG_INT_GOT_IP: {
                stop_reconnect_timer();
                s_backoff_idx = 0;
                s_is_connected = true;
                s_user_disconnect = false;

                wifi_ap_record_t ap_info = { 0 };
                esp_wifi_sta_get_ap_info(&ap_info);

                strlcpy(msg.data.ip_info.ssid, s_target_ssid, sizeof(msg.data.ip_info.ssid));
                msg.data.ip_info.rssi = ap_info.rssi;

                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                strlcpy(s_connected_ssid, s_target_ssid, sizeof(s_connected_ssid));
                s_ip_info = msg.data.ip_info;
                for (uint16_t i = 0; i < s_ap_count; i++) {
                    s_ap_list[i].is_connected = (strcmp(s_ap_list[i].ssid, s_connected_ssid) == 0);
                }
                xSemaphoreGive(s_state_mutex);

                set_state(WIFI_MGR_STATE_CONNECTED);

                ESP_LOGI(TAG, "Connected to '%s' (IP: " IPSTR ")", s_target_ssid, IP2STR(&msg.data.ip_info.ip));
                esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_CONNECTED, &msg.data.ip_info, sizeof(msg.data.ip_info), 0);
                break;
            }

            case MSG_INT_STA_DISCONNECTED:
            case MSG_INT_LOST_IP: {
                bool was_connected = s_is_connected;
                s_is_connected = false;

                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_connected_ssid[0] = '\0';
                memset(&s_ip_info, 0, sizeof(s_ip_info));
                for (uint16_t i = 0; i < s_ap_count; i++) {
                    s_ap_list[i].is_connected = false;
                }
                xSemaphoreGive(s_state_mutex);

                if (s_state != WIFI_MGR_STATE_SCANNING && s_state != WIFI_MGR_STATE_DISABLED) {
                    set_state(WIFI_MGR_STATE_DISCONNECTED);
                }

                bool will_retry = (s_wifi_enabled && !s_user_disconnect && !s_pending_connect_after_scan &&
                                   s_target_ssid[0] != '\0');
                if (was_connected || !s_user_disconnect) {
                    wifi_mgr_disconnect_info_t disc = {
                        .reason = msg.data.disconnect_reason,
                        .will_retry = will_retry,
                    };
                    esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_DISCONNECTED, &disc, sizeof(disc), 0);
                }

                if (will_retry && s_state != WIFI_MGR_STATE_SCANNING) {
                    schedule_reconnect_timer();
                }
                break;
            }

            case MSG_INT_SCAN_DONE: {
                process_scan_results();
                if (!s_wifi_enabled) {
                    set_state(WIFI_MGR_STATE_DISABLED);
                } else if (s_is_connected) {
                    set_state(WIFI_MGR_STATE_CONNECTED);
                } else if (s_pending_connect_after_scan ||
                           (!s_user_disconnect && s_target_ssid[0] != '\0')) {
                    s_pending_connect_after_scan = false;
                    start_sta_connect();
                } else {
                    set_state(WIFI_MGR_STATE_DISCONNECTED);
                }
                break;
            }

            case MSG_INT_AP_START:
                esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_AP_STARTED, NULL, 0, 0);
                break;

            case MSG_INT_AP_STOP:
                esp_event_post(WIFI_MGR_EVENTS, WIFI_MGR_EVENT_AP_STOPPED, NULL, 0, 0);
                break;

            case MSG_INT_RECONNECT_TIMER:
                if (s_wifi_enabled && !s_is_connected) {
                    if (s_state == WIFI_MGR_STATE_CONNECTING) {
                        ESP_LOGW(TAG, "Connect attempt timed out on '%s'; retrying", s_target_ssid);
                        s_user_disconnect = true;
                        esp_wifi_disconnect();
                        set_state(WIFI_MGR_STATE_DISCONNECTED);
                    }
                    if (s_state == WIFI_MGR_STATE_DISCONNECTED) {
                        start_sta_connect();
                    }
                }
                break;

            default:
                break;
        }
    }
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

esp_err_t wifi_manager_init(void)
{
    s_cmd_queue = xQueueCreate(WIFI_MGR_QUEUE_LEN, sizeof(wifi_mgr_msg_t));
    s_state_mutex = xSemaphoreCreateMutex();
    if (!s_cmd_queue || !s_state_mutex) {
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t loop_err = esp_event_loop_create_default();
    if (loop_err != ESP_OK && loop_err != ESP_ERR_INVALID_STATE) {
        return loop_err;
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();
    if (!s_sta_netif || !s_ap_netif) {
        return ESP_FAIL;
    }

    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, esp_wifi_ip_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, esp_wifi_ip_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_LOST_IP, esp_wifi_ip_event_handler, NULL, NULL));

    const esp_timer_create_args_t timer_args = {
        .callback = reconnect_timer_cb,
        .name = "wifi_reconn",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_reconn_timer));

    device_config_t dev_cfg;
    storage_get_device_config(&dev_cfg);
    strlcpy(s_target_ssid, dev_cfg.wifi_ssid, sizeof(s_target_ssid));
    strlcpy(s_target_pass, dev_cfg.wifi_password, sizeof(s_target_pass));

    /* Fallback: if app NVS config had empty SSID, recover credentials from ESP-IDF Wi-Fi NVS */
    if (s_target_ssid[0] == '\0') {
        wifi_config_t saved_sta = { 0 };
        if (esp_wifi_get_config(WIFI_IF_STA, &saved_sta) == ESP_OK && saved_sta.sta.ssid[0] != '\0') {
            strlcpy(s_target_ssid, (const char *)saved_sta.sta.ssid, sizeof(s_target_ssid));
            strlcpy(s_target_pass, (const char *)saved_sta.sta.password, sizeof(s_target_pass));
            strlcpy(dev_cfg.wifi_ssid, s_target_ssid, sizeof(dev_cfg.wifi_ssid));
            strlcpy(dev_cfg.wifi_password, s_target_pass, sizeof(dev_cfg.wifi_password));
            storage_save_device_config_async(&dev_cfg);
            ESP_LOGI(TAG, "Recovered Wi-Fi SSID '%s' from net80211 NVS", s_target_ssid);
        }
    }
    s_mode = (dev_cfg.wifi_mode <= WIFI_MGR_MODE_APSTA) ? (wifi_mgr_mode_t)dev_cfg.wifi_mode : WIFI_MGR_MODE_STA;

    BaseType_t ok = xTaskCreatePinnedToCore(
        task_wifi_manager, "TaskWifiMgr", WIFI_MGR_TASK_STACK,
        NULL, WIFI_MGR_TASK_PRIO, NULL, WIFI_MGR_TASK_CORE);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    if (dev_cfg.wifi_enabled) {
        wifi_manager_enable();
    }

    ESP_LOGI(TAG, "Initialized (Core %d, enabled=%d, mode=%d)",
             WIFI_MGR_TASK_CORE, (int)dev_cfg.wifi_enabled, (int)s_mode);
    return ESP_OK;
}

esp_err_t wifi_manager_enable(void)
{
    if (!s_cmd_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_mgr_msg_t msg = { .type = MSG_CMD_ENABLE };
    return (xQueueSend(s_cmd_queue, &msg, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t wifi_manager_disable(void)
{
    if (!s_cmd_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_mgr_msg_t msg = { .type = MSG_CMD_DISABLE };
    return (xQueueSend(s_cmd_queue, &msg, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t wifi_manager_trigger_scan(void)
{
    if (!s_cmd_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_mgr_msg_t msg = { .type = MSG_CMD_TRIGGER_SCAN };
    return (xQueueSend(s_cmd_queue, &msg, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t wifi_manager_connect(const char *ssid, const char *password, bool save_to_nvs)
{
    if (!s_cmd_queue || !ssid || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_mgr_msg_t msg = { .type = MSG_CMD_TRIGGER_CONNECT };
    strlcpy(msg.data.connect.ssid, ssid, sizeof(msg.data.connect.ssid));
    if (password) {
        strlcpy(msg.data.connect.password, password, sizeof(msg.data.connect.password));
    }
    msg.data.connect.save_to_nvs = save_to_nvs;
    return (xQueueSend(s_cmd_queue, &msg, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t wifi_manager_set_mode(wifi_mgr_mode_t mode)
{
    if (!s_cmd_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_mgr_msg_t msg = { .type = MSG_CMD_SET_MODE };
    msg.data.mode = mode;
    return (xQueueSend(s_cmd_queue, &msg, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

wifi_mgr_state_t wifi_manager_get_state(void)
{
    wifi_mgr_state_t state;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    state = s_state;
    xSemaphoreGive(s_state_mutex);
    return state;
}

esp_err_t wifi_manager_get_connected_ssid(char *out_ssid, size_t max_len)
{
    if (!out_ssid || max_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    strlcpy(out_ssid, s_connected_ssid, max_len);
    xSemaphoreGive(s_state_mutex);
    return (out_ssid[0] != '\0') ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t wifi_manager_get_ip_info(wifi_mgr_ip_info_t *out_info)
{
    if (!out_info) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool connected = (s_state == WIFI_MGR_STATE_CONNECTED);
    if (connected) {
        *out_info = s_ip_info;
    } else {
        memset(out_info, 0, sizeof(*out_info));
    }
    xSemaphoreGive(s_state_mutex);
    return connected ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t wifi_manager_get_scan_results(wifi_mgr_ap_info_t *out_aps,
                                        uint16_t max_aps,
                                        uint16_t *out_count)
{
    if (!out_aps || !out_count || max_aps == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    uint16_t copy_count = (s_ap_count < max_aps) ? s_ap_count : max_aps;
    memcpy(out_aps, s_ap_list, copy_count * sizeof(wifi_mgr_ap_info_t));
    *out_count = copy_count;
    xSemaphoreGive(s_state_mutex);
    return ESP_OK;
}
