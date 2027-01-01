// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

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
 * Protocol: Art-Net v4 on UDP port 6454 (ArtPoll 0x2000 -> ArtPollReply 0x2100 + ArtDmx 0x5000).
 */
#define ARTNET_UDP_PORT        6454
#define ARTNET_DMX_CHANNELS    512
#define ARTNET_SOURCE_NAME_LEN 64

ESP_EVENT_DECLARE_BASE(ARTNET_EVENTS);

typedef enum {
    ARTNET_EVENT_STARTED = 0,   // UDP port 6454 bound
    ARTNET_EVENT_STOPPED,       // Socket closed (network down)
    ARTNET_EVENT_ONLINE,        // payload: esp_ip4_addr_t source_ip
    ARTNET_EVENT_OFFLINE,       // failover_timeout_ms expired or network down
} artnet_event_id_t;

/**
 * @brief Art-Net status & diagnostics blackboard (copied on demand for HMI/Diagnose).
 */
typedef struct {
    uint16_t       dmx_len;             // Number of valid channels in last ArtDmx packet (0..512)
    uint16_t       universe;            // Active configured Art-Net Port-Address (0..32767, default 0)
    uint8_t        sequence;            // Last ArtDmx sequence number
    uint8_t        priority;            // Unused in Art-Net (kept for struct compatibility)
    bool           online;              // true while data received within failover_timeout_ms
    bool           listening;           // true while UDP port 6454 socket is bound
    int64_t        last_rx_us;          // esp_timer_get_time() of last valid data packet
    uint32_t       rx_dmx_packets;      // Total valid ArtDmx packets received for target universe
    uint32_t       rx_dropped_packets;  // Malformed or other-universe packets
    uint32_t       fps;                 // Measured ArtDmx packets/sec
    esp_ip4_addr_t source_ip;           // IPv4 of active Art-Net sender
    char           source_name[ARTNET_SOURCE_NAME_LEN]; // Sender short/long name or IP string
} artnet_status_t;

/**
 * @brief Initialize Art-Net blackboard, register Wi-Fi event hooks, and start TaskArtNet on Core 0.
 *        Must be called after storage_service_init() and wifi_manager_init().
 */
esp_err_t artnet_init(void);

/**
 * @brief Update the active Art-Net universe (0-based Port-Address 0..32767) at runtime.
 */
esp_err_t artnet_set_universe(uint16_t universe_0_based);

/**
 * @brief Update the Art-Net failover watchdog timeout in milliseconds.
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

/**
 * @brief Return the timestamp (esp_timer_get_time() in us) and packet counter of the
 *        most recent valid ArtDmx frame written to the blackboard (for latency probe).
 */
void artnet_get_last_rx_timing(int64_t *out_rx_us, uint32_t *out_packet_id);

#ifdef __cplusplus
}
#endif
