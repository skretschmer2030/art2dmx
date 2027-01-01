// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_netif_ip_addr.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_MGR_MAX_SCAN_APS 20

ESP_EVENT_DECLARE_BASE(WIFI_MGR_EVENTS);

typedef enum {
    WIFI_MGR_EVENT_ENABLED = 0,
    WIFI_MGR_EVENT_DISABLED,
    WIFI_MGR_EVENT_SCAN_STARTED,
    WIFI_MGR_EVENT_SCAN_DONE,       // payload: uint16_t ap_count
    WIFI_MGR_EVENT_CONNECTING,      // payload: char ssid[33]
    WIFI_MGR_EVENT_CONNECTED,       // payload: wifi_mgr_ip_info_t
    WIFI_MGR_EVENT_DISCONNECTED,    // payload: wifi_mgr_disconnect_info_t
    WIFI_MGR_EVENT_AP_STARTED,
    WIFI_MGR_EVENT_AP_STOPPED,
} wifi_mgr_event_id_t;

typedef enum {
    WIFI_MGR_STATE_DISABLED = 0,
    WIFI_MGR_STATE_DISCONNECTED,
    WIFI_MGR_STATE_SCANNING,
    WIFI_MGR_STATE_CONNECTING,
    WIFI_MGR_STATE_CONNECTED,
    WIFI_MGR_STATE_AP_MODE,
} wifi_mgr_state_t;

typedef enum {
    WIFI_MGR_MODE_STA = 0,
    WIFI_MGR_MODE_AP,
    WIFI_MGR_MODE_APSTA,
} wifi_mgr_mode_t;

typedef struct {
    char    ssid[33];
    int8_t  rssi;
    uint8_t authmode;       // wifi_auth_mode_t
    bool    is_connected;   // true if this AP is the currently connected SSID
} wifi_mgr_ap_info_t;

typedef struct {
    esp_ip4_addr_t ip;
    esp_ip4_addr_t netmask;
    esp_ip4_addr_t gw;
    char           ssid[33];
    int8_t         rssi;
} wifi_mgr_ip_info_t;

typedef struct {
    uint8_t reason;
    bool    will_retry;
} wifi_mgr_disconnect_info_t;

/**
 * @brief Initialize netif, Wi-Fi driver, event handlers, and start TaskWifiMgr on Core 0.
 *        Must be called after storage_service_init().
 */
esp_err_t wifi_manager_init(void);

esp_err_t wifi_manager_enable(void);
esp_err_t wifi_manager_disable(void);
esp_err_t wifi_manager_trigger_scan(void);
esp_err_t wifi_manager_connect(const char *ssid, const char *password, bool save_to_nvs);
esp_err_t wifi_manager_set_mode(wifi_mgr_mode_t mode);

wifi_mgr_state_t wifi_manager_get_state(void);
esp_err_t wifi_manager_get_connected_ssid(char *out_ssid, size_t max_len);
esp_err_t wifi_manager_get_ip_info(wifi_mgr_ip_info_t *out_info);
esp_err_t wifi_manager_get_scan_results(wifi_mgr_ap_info_t *out_aps,
                                        uint16_t max_aps,
                                        uint16_t *out_count);

#ifdef __cplusplus
}
#endif
