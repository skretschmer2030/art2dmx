// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "artnet.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"

#include "storage_service.h"
#include "wifi_manager.h"
#include "dmx_engine.h"

/*
 * Network DMX input via Art-Net v4 (UDP port 6454).
 *
 * Supported OpCodes:
 * - OpPoll      (0x2000): Replies immediately with a 239-byte OpPollReply (0x2100)
 *                         directly to the requester (Unicast) so Art-Net controllers
 *                         and unicast bridges discover this node's IP and universe.
 * - OpPollReply (0x2100): Ignored silently.
 * - OpDmx       (0x5000): Validates protocol version >= 14 and target universe, copies
 *                         up to 512 DMX channels into the blackboard, and notifies
 *                         TaskDmxOut immediately for low-jitter phase-locked output.
 */

static const char *TAG = "artnet";

ESP_EVENT_DEFINE_BASE(ARTNET_EVENTS);

/* Set to 1 to enable per-packet debug output on UART0 */
#define ARTNET_DEBUG_RX             0

/* Set to 1 to enable arrival jitter, sequence gap, and ch1 step instrumentation */
#define ARTNET_TIMING_PROBE         0
#define ARTNET_PROBE_INTERVAL_S     3

/* Interval of the periodic status summary while ONLINE (0 = disabled) */
#define ARTNET_STATS_INTERVAL_S     10

#define ARTNET_HEADER_ID_LEN        8
#define ARTNET_MIN_PACKET_LEN       10      /* "Art-Net\0" + OpCode (2B LE) */
#define ARTNET_DMX_HEADER_LEN       18      /* Header up to DMX payload */
#define ARTNET_POLL_MIN_LEN         12      /* "Art-Net\0" + OpCode + ProtVer */
#define ARTNET_POLL_REPLY_LEN       239     /* Standard ArtPollReply packet size */
#define ARTNET_RX_BUF_SIZE          600

#define ARTNET_OPCODE_POLL          0x2000U
#define ARTNET_OPCODE_POLL_REPLY    0x2100U
#define ARTNET_OPCODE_DMX           0x5000U
#define ARTNET_OPCODE_SYNC          0x5200U

#define ARTNET_PROT_VER             14U
#define ARTNET_UNIVERSE_MAX         0x7FFFU /* 15-bit Port-Address (0..32767) */

#define ARTNET_RECV_TIMEOUT_MS      200
#define ARTNET_DEFAULT_TIMEOUT_MS   3000

static const uint8_t ARTNET_ID[ARTNET_HEADER_ID_LEN] = {
    'A', 'r', 't', '-', 'N', 'e', 't', 0x00
};

/* --------------------------------------------------------------------------
 * Blackboard State (Single writer: TaskArtNet, multiple readers)
 * -------------------------------------------------------------------------- */
static portMUX_TYPE    s_bb_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t         s_dmx_universe[ARTNET_DMX_CHANNELS];
static artnet_status_t s_status;

static uint16_t        s_failover_timeout_ms = ARTNET_DEFAULT_TIMEOUT_MS;
static volatile bool   s_net_up = false;
static TaskHandle_t    s_artnet_task = NULL;

/* Static RX/TX buffers for TaskArtNet (zero heap allocation in packet loop) */
static uint8_t         s_rx_buf[ARTNET_RX_BUF_SIZE];
static uint8_t         s_poll_reply_buf[ARTNET_POLL_REPLY_LEN];

#if ARTNET_TIMING_PROBE
typedef struct {
    int64_t  prev_rx_us;
    uint32_t count;
    uint32_t dt_min_us;
    uint32_t dt_max_us;
    uint64_t dt_sum_us;
    uint32_t burst_lt_5ms;
    uint32_t late_gt_45ms;
    uint32_t seq_gaps;
    uint8_t  prev_ch1;
    bool     has_prev_ch1;
    uint8_t  ch1_max_step;
    uint32_t ch1_changes;
} artnet_probe_t;

static artnet_probe_t s_probe;
#endif

static inline uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint16_t read_be16(const uint8_t *p)
{
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}

static inline void count_dropped(void)
{
    taskENTER_CRITICAL(&s_bb_mux);
    s_status.rx_dropped_packets++;
    taskEXIT_CRITICAL(&s_bb_mux);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_data;

    bool wake = false;

    switch (event_id) {
        case WIFI_MGR_EVENT_CONNECTED:
        case WIFI_MGR_EVENT_AP_STARTED:
            s_net_up = true;
            wake = true;
            break;

        case WIFI_MGR_EVENT_DISCONNECTED:
        case WIFI_MGR_EVENT_DISABLED:
        case WIFI_MGR_EVENT_AP_STOPPED:
            s_net_up = false;
            wake = true;
            break;

        default:
            break;
    }

    if (wake && s_artnet_task != NULL) {
        xTaskNotifyGive(s_artnet_task);
    }
}

static int open_artnet_socket(void)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        ESP_LOGE(TAG, "Failed to create UDP socket: errno %d", errno);
        return -1;
    }

    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &opt, sizeof(opt));

    struct timeval tv = {
        .tv_sec = 0,
        .tv_usec = ARTNET_RECV_TIMEOUT_MS * 1000,
    };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in bind_addr = {0};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(ARTNET_UDP_PORT);
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sock, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) < 0) {
        ESP_LOGE(TAG, "Failed to bind UDP port %d: errno %d", ARTNET_UDP_PORT, errno);
        close(sock);
        return -1;
    }

    taskENTER_CRITICAL(&s_bb_mux);
    s_status.listening = true;
    taskEXIT_CRITICAL(&s_bb_mux);

    ESP_LOGI(TAG, "Art-Net listening on UDP port %d", ARTNET_UDP_PORT);
    esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_STARTED, NULL, 0, 0);
    return sock;
}

static void go_offline(const char *reason)
{
    bool was_online;

    taskENTER_CRITICAL(&s_bb_mux);
    was_online = s_status.online;
    s_status.online = false;
    s_status.fps = 0;
    taskEXIT_CRITICAL(&s_bb_mux);

    if (was_online) {
        ESP_LOGW(TAG, "Art-Net OFFLINE (%s)", reason);
        esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_OFFLINE, NULL, 0, 0);
    }
}

static void close_artnet_socket(int *sock)
{
    if (*sock >= 0) {
        close(*sock);
        *sock = -1;
    }

    go_offline("network down");

    bool was_listening;
    taskENTER_CRITICAL(&s_bb_mux);
    was_listening = s_status.listening;
    s_status.listening = false;
    taskEXIT_CRITICAL(&s_bb_mux);

    if (was_listening) {
        ESP_LOGI(TAG, "Socket closed");
        esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_STOPPED, NULL, 0, 0);
    }
}

/**
 * @brief Build and send a 239-byte ArtPollReply (0x2100) to the ArtPoll sender.
 */
static void send_art_poll_reply(int sock, const struct sockaddr_in *from_addr, uint16_t universe)
{
    wifi_mgr_ip_info_t ip_info = {0};
    wifi_manager_get_ip_info(&ip_info);

    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);

    bool is_online;
    taskENTER_CRITICAL(&s_bb_mux);
    is_online = s_status.online;
    taskEXIT_CRITICAL(&s_bb_mux);

    uint8_t *r = s_poll_reply_buf;
    memset(r, 0, sizeof(s_poll_reply_buf));

    /* 0..7: ID "Art-Net\0" */
    memcpy(&r[0], ARTNET_ID, ARTNET_HEADER_ID_LEN);

    /* 8..9: OpCode = 0x2100 (OpPollReply, little-endian) */
    r[8] = (uint8_t)(ARTNET_OPCODE_POLL_REPLY & 0xFF);
    r[9] = (uint8_t)((ARTNET_OPCODE_POLL_REPLY >> 8) & 0xFF);

    /* 10..13: Node IPv4 address */
    memcpy(&r[10], &ip_info.ip.addr, 4);

    /* 14..15: Port = 0x1936 (6454, little-endian) */
    r[14] = (uint8_t)(ARTNET_UDP_PORT & 0xFF);
    r[15] = (uint8_t)((ARTNET_UDP_PORT >> 8) & 0xFF);

    /* 16..17: VersInfoH/L = 1.0 */
    r[16] = 0x01;
    r[17] = 0x00;

    /* 18: NetSwitch (bits 14..8 of 15-bit Port-Address) */
    r[18] = (uint8_t)((universe >> 8) & 0x7F);
    /* 19: SubSwitch (bits 7..4 of 15-bit Port-Address) */
    r[19] = (uint8_t)((universe >> 4) & 0x0F);

    /* 20..21: OEM = 0xFFFF */
    r[20] = 0xFF;
    r[21] = 0xFF;

    /* 23: Status1 (Normal firmware boot, indicators normal) */
    r[23] = 0xE0;

    /* 24..25: ESTA Manufacturer Code ("ES") */
    r[24] = 'E';
    r[25] = 'S';

    /* 26..43: ShortName (18 bytes null-terminated) */
    snprintf((char *)&r[26], 18, "art2dmx");

    /* 44..107: LongName (64 bytes null-terminated) */
    snprintf((char *)&r[44], 64, "art2dmx ESP32-S3 Smart DMX Panel (Uni %u)", (unsigned)universe);

    /* 108..171: NodeReport (64 bytes null-terminated) */
    snprintf((char *)&r[108], 64, "#0001 [0000] art2dmx OK (Uni %u)", (unsigned)universe);

    /* 172..173: NumPortsH/L = 1 DMX512 Output Port */
    r[172] = 0x00;
    r[173] = 0x01;

    /* 174..177: PortTypes[4] -> Port 0 = 0x80 (Output from Art-Net to DMX512) */
    r[174] = 0x80;

    /* 182..185: GoodOutput[4] -> Port 0 = 0x80 when actively transmitting */
    r[182] = is_online ? 0x80 : 0x00;

    /* 190..193: SwOut[4] -> low 4 bits of Universe for Port 0 */
    r[190] = (uint8_t)(universe & 0x0F);

    /* 200: Style = 0x00 (StNode: DMX to/from Art-Net device) */
    r[200] = 0x00;

    /* 201..206: MAC Address */
    memcpy(&r[201], mac, 6);

    /* 207..210: BindIp */
    memcpy(&r[207], &ip_info.ip.addr, 4);
    /* 211: BindIndex = 1 */
    r[211] = 1;

    /* 212: Status2 (DHCP capable + DHCP used + 15-bit Port-Address supported) */
    r[212] = 0x0E;

    /* Send directly back to the requester IP & port (Unicast) */
    struct sockaddr_in dest = *from_addr;
    sendto(sock, r, sizeof(s_poll_reply_buf), 0, (struct sockaddr *)&dest, sizeof(dest));

    /* If the requester sent ArtPoll from an ephemeral port != 6454, also send to port 6454
     * in case their listener socket is bound to 6454. */
    if (ntohs(from_addr->sin_port) != ARTNET_UDP_PORT) {
        dest.sin_port = htons(ARTNET_UDP_PORT);
        sendto(sock, r, sizeof(s_poll_reply_buf), 0, (struct sockaddr *)&dest, sizeof(dest));
    }

    esp_ip4_addr_t src_ip = { .addr = from_addr->sin_addr.s_addr };
    ESP_LOGI(TAG, "RX ArtPoll from " IPSTR ":%u -> sent ArtPollReply (Uni %u)",
             IP2STR(&src_ip), (unsigned)ntohs(from_addr->sin_port), (unsigned)universe);
}

/**
 * @brief Validate and handle one received Art-Net packet.
 * @return true if a valid ArtDmx (0x5000) packet for the target universe was applied.
 */
static bool handle_artnet_packet(int sock, ssize_t rx_len, const struct sockaddr_in *from_addr,
                                 uint16_t target_universe, int64_t now_us,
                                 bool *out_became_online)
{
    esp_ip4_addr_t src_ip = { .addr = from_addr->sin_addr.s_addr };
    const uint8_t *p = s_rx_buf;

    *out_became_online = false;

    if (rx_len < ARTNET_MIN_PACKET_LEN ||
        memcmp(&p[0], ARTNET_ID, ARTNET_HEADER_ID_LEN) != 0) {
#if ARTNET_DEBUG_RX
        ESP_LOGW(TAG, "RX non-Art-Net UDP packet from " IPSTR " (len=%d)", IP2STR(&src_ip), (int)rx_len);
#endif
        count_dropped();
        return false;
    }

    uint16_t opcode = read_le16(&p[8]);

    if (opcode == ARTNET_OPCODE_POLL) {
        if (rx_len >= ARTNET_POLL_MIN_LEN && read_be16(&p[10]) >= ARTNET_PROT_VER) {
            send_art_poll_reply(sock, from_addr, target_universe);
        }
        return false;
    }

    if (opcode == ARTNET_OPCODE_POLL_REPLY || opcode == ARTNET_OPCODE_SYNC) {
        /* Ignore our own or other nodes' ArtPollReply and ArtSync packets */
        return false;
    }

    if (opcode != ARTNET_OPCODE_DMX || rx_len < ARTNET_DMX_HEADER_LEN) {
#if ARTNET_DEBUG_RX
        ESP_LOGW(TAG, "RX Art-Net unsupported opcode=0x%04X len=%d from " IPSTR,
                 (unsigned)opcode, (int)rx_len, IP2STR(&src_ip));
#endif
        count_dropped();
        return false;
    }

    /* --- OpDmx (0x5000) --- */
    uint16_t prot_ver = read_be16(&p[10]);
    uint8_t  sequence = p[12];
    uint8_t  physical = p[13];
    uint8_t  sub_uni  = p[14];
    uint8_t  net      = p[15] & 0x7F;
    uint16_t universe = ((uint16_t)net << 8) | (uint16_t)sub_uni;
    uint16_t dmx_len  = read_be16(&p[16]);

    if (prot_ver < ARTNET_PROT_VER ||
        dmx_len < 1 ||
        dmx_len > ARTNET_DMX_CHANNELS ||
        (ARTNET_DMX_HEADER_LEN + (ssize_t)dmx_len) > rx_len) {
#if ARTNET_DEBUG_RX
        ESP_LOGW(TAG, "RX ArtDmx malformed from " IPSTR " (ver=%u dmx_len=%u rx_len=%d)",
                 IP2STR(&src_ip), (unsigned)prot_ver, (unsigned)dmx_len, (int)rx_len);
#endif
        count_dropped();
        return false;
    }

    if (universe != target_universe) {
#if ARTNET_DEBUG_RX
        ESP_LOGW(TAG, "RX ArtDmx other universe from " IPSTR " (uni=%u target=%u)",
                 IP2STR(&src_ip), (unsigned)universe, (unsigned)target_universe);
#endif
        count_dropped();
        return false;
    }

    /* Sequence check (0x00 in Art-Net means sequence tracking disabled by sender) */
    if (sequence != 0) {
        bool online_now;
        uint8_t last_seq;
        taskENTER_CRITICAL(&s_bb_mux);
        online_now = s_status.online;
        last_seq = s_status.sequence;
        taskEXIT_CRITICAL(&s_bb_mux);

        if (online_now && last_seq != 0) {
            int8_t diff = (int8_t)(sequence - last_seq);
            if (diff < 0 && diff > -20) {
#if ARTNET_DEBUG_RX
                ESP_LOGW(TAG, "RX ArtDmx out-of-order from " IPSTR " (seq=%u last=%u)",
                         IP2STR(&src_ip), (unsigned)sequence, (unsigned)last_seq);
#endif
                count_dropped();
                return false;
            }
        }
    }

    /* --- Apply to blackboard --- */
    taskENTER_CRITICAL(&s_bb_mux);
#if ARTNET_TIMING_PROBE
    uint8_t prev_seq = s_status.sequence;
    bool was_online = s_status.online;
#endif
    memcpy(s_dmx_universe, &p[ARTNET_DMX_HEADER_LEN], dmx_len);
    if (dmx_len < ARTNET_DMX_CHANNELS) {
        memset(&s_dmx_universe[dmx_len], 0, ARTNET_DMX_CHANNELS - dmx_len);
    }
    *out_became_online = !s_status.online;
    s_status.dmx_len = dmx_len;
    s_status.sequence = sequence;
    s_status.priority = physical;
    s_status.online = true;
    s_status.last_rx_us = now_us;
    s_status.rx_dmx_packets++;
    s_status.source_ip = src_ip;
    snprintf(s_status.source_name, sizeof(s_status.source_name), "Art-Net (" IPSTR ")", IP2STR(&src_ip));
    taskEXIT_CRITICAL(&s_bb_mux);

#if ARTNET_TIMING_PROBE
    if (s_probe.prev_rx_us > 0) {
        int64_t dt_us = now_us - s_probe.prev_rx_us;
        if (dt_us < 0) {
            dt_us = 0;
        }
        uint32_t dt = (uint32_t)dt_us;
        if (s_probe.count == 0 || dt < s_probe.dt_min_us) {
            s_probe.dt_min_us = dt;
        }
        if (dt > s_probe.dt_max_us) {
            s_probe.dt_max_us = dt;
        }
        s_probe.dt_sum_us += dt;
        s_probe.count++;
        if (dt < 5000U) {
            s_probe.burst_lt_5ms++;
        } else if (dt > 45000U) {
            s_probe.late_gt_45ms++;
        }
    }
    s_probe.prev_rx_us = now_us;

    if (was_online && sequence != 0 && prev_seq != 0) {
        uint8_t expected = (prev_seq == 255) ? 1 : (uint8_t)(prev_seq + 1);
        if (sequence != expected && sequence != (uint8_t)(prev_seq + 1)) {
            s_probe.seq_gaps++;
        }
    }

    uint8_t ch1 = (dmx_len > 0) ? p[ARTNET_DMX_HEADER_LEN] : 0;
    if (s_probe.has_prev_ch1) {
        uint8_t step = (ch1 >= s_probe.prev_ch1) ? (ch1 - s_probe.prev_ch1) : (s_probe.prev_ch1 - ch1);
        if (step > 0) {
            s_probe.ch1_changes++;
            if (step > s_probe.ch1_max_step) {
                s_probe.ch1_max_step = step;
            }
        }
    }
    s_probe.prev_ch1 = ch1;
    s_probe.has_prev_ch1 = true;
#endif

#if ARTNET_DEBUG_RX
    ESP_LOGI(TAG, "RX ArtDmx from " IPSTR " (uni=%u, seq=%u, len=%u, ch1..4=[%u,%u,%u,%u])",
             IP2STR(&src_ip), (unsigned)universe, (unsigned)sequence, (unsigned)dmx_len,
             (dmx_len > 0) ? (unsigned)p[18] : 0U,
             (dmx_len > 1) ? (unsigned)p[19] : 0U,
             (dmx_len > 2) ? (unsigned)p[20] : 0U,
             (dmx_len > 3) ? (unsigned)p[21] : 0U);
#endif

    return true;
}

static void artnet_task(void *arg)
{
    (void)arg;

    int sock = -1;
    uint32_t fps_counter = 0;
    uint32_t stats_seconds = 0;
    uint32_t probe_seconds = 0;
    (void)stats_seconds;
    (void)probe_seconds;
    int64_t fps_window_start_us = esp_timer_get_time();

    ESP_LOGI(TAG, "TaskArtNet (Art-Net v4, UDP %d) started on Core %d",
             ARTNET_UDP_PORT, xPortGetCoreID());

    while (1) {
        if (!s_net_up) {
            if (sock >= 0) {
                close_artnet_socket(&sock);
            }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            continue;
        }

        if (sock < 0) {
            sock = open_artnet_socket();
            if (sock < 0) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            fps_counter = 0;
            fps_window_start_us = esp_timer_get_time();
        }

        uint16_t target_universe;
        taskENTER_CRITICAL(&s_bb_mux);
        target_universe = s_status.universe;
        taskEXIT_CRITICAL(&s_bb_mux);

        struct sockaddr_in from_addr;
        socklen_t from_len = sizeof(from_addr);
        ssize_t rx_len = recvfrom(sock, s_rx_buf, sizeof(s_rx_buf), 0,
                                  (struct sockaddr *)&from_addr, &from_len);

        int64_t now_us = esp_timer_get_time();

        if (rx_len > 0) {
            bool got_valid_dmx = false;

            /* Process packet and drain any back-to-back queued packets in the socket buffer
             * so TaskDmxOut immediately outputs the latest frame. */
            do {
                bool became_online = false;
                if (handle_artnet_packet(sock, rx_len, &from_addr, target_universe, now_us,
                                         &became_online)) {
                    fps_counter++;
                    got_valid_dmx = true;

                    if (became_online) {
                        esp_ip4_addr_t src_ip = { .addr = from_addr.sin_addr.s_addr };
                        ESP_LOGI(TAG, "Art-Net ONLINE (universe %u, src=" IPSTR ")",
                                 (unsigned)target_universe, IP2STR(&src_ip));
                        esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_ONLINE,
                                       &src_ip, sizeof(src_ip), 0);
                    }
                }

                from_len = sizeof(from_addr);
                rx_len = recvfrom(sock, s_rx_buf, sizeof(s_rx_buf), MSG_DONTWAIT,
                                  (struct sockaddr *)&from_addr, &from_len);
                if (rx_len > 0) {
                    now_us = esp_timer_get_time();
                }
            } while (rx_len > 0);

            if (got_valid_dmx) {
                dmx_engine_notify_new_frame();
            }
        }

        /* Periodic 1-second FPS calculation */
        int64_t fps_elapsed_us = now_us - fps_window_start_us;
        if (fps_elapsed_us >= 1000000LL) {
            uint32_t measured_fps = (uint32_t)((fps_counter * 1000000ULL) / (uint64_t)fps_elapsed_us);
            taskENTER_CRITICAL(&s_bb_mux);
            s_status.fps = s_status.online ? measured_fps : 0;
            taskEXIT_CRITICAL(&s_bb_mux);

            fps_counter = 0;
            fps_window_start_us = now_us;

#if ARTNET_TIMING_PROBE
            if (++probe_seconds >= ARTNET_PROBE_INTERVAL_S) {
                probe_seconds = 0;
                if (s_probe.count > 0) {
                    uint32_t avg_us = (uint32_t)(s_probe.dt_sum_us / s_probe.count);
                    ESP_LOGI(TAG,
                             "[PROBE-RX] pkts=%lu dt_ms(min/avg/max)=%.2f/%.2f/%.2f "
                             "burst(<5ms)=%lu late(>45ms)=%lu seq_gaps=%lu "
                             "ch1=%u(changes=%lu,max_step=%u)",
                             (unsigned long)s_probe.count,
                             (double)s_probe.dt_min_us / 1000.0,
                             (double)avg_us / 1000.0,
                             (double)s_probe.dt_max_us / 1000.0,
                             (unsigned long)s_probe.burst_lt_5ms,
                             (unsigned long)s_probe.late_gt_45ms,
                             (unsigned long)s_probe.seq_gaps,
                             (unsigned)s_probe.prev_ch1,
                             (unsigned long)s_probe.ch1_changes,
                             (unsigned)s_probe.ch1_max_step);
                }
                int64_t keep_prev_us = s_probe.prev_rx_us;
                uint8_t keep_prev_ch1 = s_probe.prev_ch1;
                bool keep_has_ch1 = s_probe.has_prev_ch1;
                memset(&s_probe, 0, sizeof(s_probe));
                s_probe.prev_rx_us = keep_prev_us;
                s_probe.prev_ch1 = keep_prev_ch1;
                s_probe.has_prev_ch1 = keep_has_ch1;
            }
#endif

#if ARTNET_STATS_INTERVAL_S > 0
            if (++stats_seconds >= ARTNET_STATS_INTERVAL_S) {
                stats_seconds = 0;
                artnet_status_t st;
                artnet_get_status(&st);
                if (st.online) {
                    ESP_LOGI(TAG, "Art-Net stats: uni=%u src=" IPSTR " fps=%lu rx=%lu dropped=%lu ch1..4=[%u,%u,%u,%u]",
                             (unsigned)st.universe, IP2STR(&st.source_ip),
                             (unsigned long)st.fps, (unsigned long)st.rx_dmx_packets,
                             (unsigned long)st.rx_dropped_packets,
                             (unsigned)s_dmx_universe[0], (unsigned)s_dmx_universe[1],
                             (unsigned)s_dmx_universe[2], (unsigned)s_dmx_universe[3]);
                }
            }
#endif
        }

        /* Heartbeat failover watchdog */
        bool timed_out = false;
        uint16_t timeout_ms = s_failover_timeout_ms;

        taskENTER_CRITICAL(&s_bb_mux);
        if (s_status.online &&
            (now_us - s_status.last_rx_us) > ((int64_t)timeout_ms * 1000LL)) {
            timed_out = true;
        }
        taskEXIT_CRITICAL(&s_bb_mux);

        if (timed_out) {
            go_offline("watchdog timeout");
        }
    }
}

esp_err_t artnet_init(void)
{
    if (s_artnet_task != NULL) {
        return ESP_OK;
    }

    device_config_t cfg;
    storage_get_device_config(&cfg);

    memset(s_dmx_universe, 0, sizeof(s_dmx_universe));
    memset(&s_status, 0, sizeof(s_status));

    /* Default to Art-Net Universe 0 (legacy sACN config stored 1 as default) */
    s_status.universe = (cfg.artnet_universe == 1) ? 0 : (cfg.artnet_universe & ARTNET_UNIVERSE_MAX);
    s_failover_timeout_ms = (cfg.failover_timeout_ms >= 3000) ? cfg.failover_timeout_ms : ARTNET_DEFAULT_TIMEOUT_MS;

    wifi_mgr_state_t wifi_state = wifi_manager_get_state();
    s_net_up = (wifi_state == WIFI_MGR_STATE_CONNECTED || wifi_state == WIFI_MGR_STATE_AP_MODE);

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_MGR_EVENTS, ESP_EVENT_ANY_ID,
                                               &wifi_event_handler, NULL));

    BaseType_t ok = xTaskCreatePinnedToCore(artnet_task, "TaskArtNet", 4096,
                                            NULL, 4, &s_artnet_task, 0);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create TaskArtNet");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Initialized Art-Net v4 (Core 0, UDP %d, universe=%u, failover=%u ms)",
             ARTNET_UDP_PORT, (unsigned)s_status.universe, (unsigned)s_failover_timeout_ms);
    return ESP_OK;
}

esp_err_t artnet_set_universe(uint16_t universe_0_based)
{
    if (universe_0_based > ARTNET_UNIVERSE_MAX) {
        return ESP_ERR_INVALID_ARG;
    }

    taskENTER_CRITICAL(&s_bb_mux);
    s_status.universe = universe_0_based;
    taskEXIT_CRITICAL(&s_bb_mux);

    ESP_LOGI(TAG, "Art-Net Universe set to %u", (unsigned)universe_0_based);
    return ESP_OK;
}

esp_err_t artnet_set_failover_timeout(uint16_t timeout_ms)
{
    if (timeout_ms < 100) {
        return ESP_ERR_INVALID_ARG;
    }

    s_failover_timeout_ms = timeout_ms;
    ESP_LOGI(TAG, "Failover timeout set to %u ms", (unsigned)timeout_ms);
    return ESP_OK;
}

void artnet_get_status(artnet_status_t *out_status)
{
    if (out_status == NULL) {
        return;
    }

    taskENTER_CRITICAL(&s_bb_mux);
    *out_status = s_status;
    taskEXIT_CRITICAL(&s_bb_mux);
}

bool artnet_get_link_info(uint32_t *out_fps, uint32_t *out_rx_packets)
{
    bool online;
    uint32_t fps;
    uint32_t rx;

    taskENTER_CRITICAL(&s_bb_mux);
    online = s_status.online;
    fps = s_status.fps;
    rx = s_status.rx_dmx_packets;
    taskEXIT_CRITICAL(&s_bb_mux);

    if (out_fps != NULL) {
        *out_fps = fps;
    }
    if (out_rx_packets != NULL) {
        *out_rx_packets = rx;
    }
    return online;
}

void artnet_get_dmx(uint8_t *out_dmx_512, bool *out_online)
{
    taskENTER_CRITICAL(&s_bb_mux);
    if (out_dmx_512 != NULL) {
        memcpy(out_dmx_512, s_dmx_universe, ARTNET_DMX_CHANNELS);
    }
    if (out_online != NULL) {
        *out_online = s_status.online;
    }
    taskEXIT_CRITICAL(&s_bb_mux);
}

void artnet_get_last_rx_timing(int64_t *out_rx_us, uint32_t *out_packet_id)
{
    taskENTER_CRITICAL(&s_bb_mux);
    if (out_rx_us != NULL) {
        *out_rx_us = s_status.last_rx_us;
    }
    if (out_packet_id != NULL) {
        *out_packet_id = s_status.rx_dmx_packets;
    }
    taskEXIT_CRITICAL(&s_bb_mux);
}
