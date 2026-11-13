#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_netif_ip_addr.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Network DMX input component.
 * Protocol: sACN / ANSI E1.31 (Streaming ACN) on UDP port 5568, multicast 239.255.<uni_hi>.<uni_lo>.
 * (Module keeps the historical "artnet" name used by the UI and device_config_t.)
 */
#define ARTNET_UDP_PORT     5568    // sACN / E1.31 ACN_SDT_MULTICAST_PORT
#define ARTNET_DMX_CHANNELS 512
#define ARTNET_SOURCE_NAME_LEN 64

ESP_EVENT_DECLARE_BASE(ARTNET_EVENTS);

typedef enum {
    ARTNET_EVENT_STARTED = 0,   // UDP port 5568 bound and multicast group joined
    ARTNET_EVENT_STOPPED,       // Socket closed (network down)
    ARTNET_EVENT_ONLINE,        // payload: esp_ip4_addr_t source_ip
    ARTNET_EVENT_OFFLINE,       // failover_timeout_ms expired, stream terminated or network down
} artnet_event_id_t;

/**
 * @brief sACN status & diagnostics blackboard (copied on demand for HMI/Diagnose).
 */
typedef struct {
    uint16_t       dmx_len;             // Number of valid channels in last data packet (0..512)
    uint16_t       universe;            // Active configured sACN universe (1..63999)
    uint8_t        sequence;            // Last E1.31 sequence number
    uint8_t        priority;            // Last E1.31 source priority (0..200, default 100)
    bool           online;              // true while data received within failover_timeout_ms
    bool           listening;           // true while UDP port 5568 socket is bound
    int64_t        last_rx_us;          // esp_timer_get_time() of last valid data packet
    uint32_t       rx_dmx_packets;      // Total valid data packets received for target universe
    uint32_t       rx_dropped_packets;  // Malformed, preview, non-zero start code or other-universe packets
    uint32_t       fps;                 // Measured data packets/sec
    esp_ip4_addr_t source_ip;           // IPv4 of active sACN sender (e.g. dot2 onPC)
    char           source_name[ARTNET_SOURCE_NAME_LEN]; // E1.31 source name (e.g. "dot2 onPC")
} artnet_status_t;

/**
 * @brief Initialize sACN blackboard, register Wi-Fi event hooks, and start TaskArtNet on Core 0.
 *        Must be called after storage_service_init() and wifi_manager_init().
 */
esp_err_t artnet_init(void);

/**
 * @brief Update the active sACN universe at runtime (1..63999). TaskArtNet re-joins the
 *        matching multicast group 239.255.<hi>.<lo> automatically.
 */
esp_err_t artnet_set_universe(uint16_t universe_1_based);

/**
 * @brief Update the sACN failover watchdog timeout in milliseconds.
 */
esp_err_t artnet_set_failover_timeout(uint16_t timeout_ms);

/**
 * @brief Thread-safe getter that copies artnet_status_t for HMI / Diagnose access.
 */
void artnet_get_status(artnet_status_t *out_status);

/**
 * @brief Lightweight getter for the Top-bar status LED/label (avoids copying the 112-byte status struct).
 * @return true if sACN link is currently online.
 */
bool artnet_get_link_info(uint32_t *out_fps, uint32_t *out_rx_packets);

/**
 * @brief Fast critical-section copy of the 512-byte DMX array (plus optional online flag)
 *        for TaskDmxOut and Scene Recorder.
 */
void artnet_get_dmx(uint8_t *out_dmx_512, bool *out_online);

#ifdef __cplusplus
}
#endif
