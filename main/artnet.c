#include "artnet.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "storage_service.h"
#include "wifi_manager.h"

/*
 * Network DMX input via sACN / ANSI E1.31 (Streaming ACN).
 *
 * - UDP port 5568, multicast group 239.255.<universe_hi>.<universe_lo> (unicast also accepted)
 * - Only E1.31 data packets (root vector 0x00000004, framing vector 0x00000002,
 *   DMP vector 0x02, START code 0x00) are applied to the blackboard.
 * - Universe sync / discovery packets (root vector 0x00000008) are ignored.
 */

static const char *TAG = "artnet";

ESP_EVENT_DEFINE_BASE(ARTNET_EVENTS);

/* Set to 1 to enable per-packet debug output on UART0 */
#define SACN_DEBUG_RX           0

/* Interval of the periodic status summary while ONLINE (0 = disabled) */
#define SACN_STATS_INTERVAL_S   10

#define SACN_MIN_PACKET_LEN     126     /* Header up to and including START code */
#define SACN_MAX_PACKET_LEN     638     /* 126 + 512 slots */
#define SACN_RX_BUF_SIZE        700

#define SACN_VECTOR_ROOT_DATA       0x00000004UL
#define SACN_VECTOR_ROOT_EXTENDED   0x00000008UL
#define SACN_VECTOR_FRAME_DATA      0x00000002UL
#define SACN_VECTOR_DMP_SET_PROP    0x02
#define SACN_DMP_ADDR_DATA_TYPE     0xA1

#define SACN_OPT_PREVIEW_DATA       0x80
#define SACN_OPT_STREAM_TERMINATED  0x40

#define SACN_UNIVERSE_MIN       1
#define SACN_UNIVERSE_MAX       63999

#define SACN_RECV_TIMEOUT_MS    200
#define SACN_DEFAULT_TIMEOUT    1500

static const uint8_t SACN_ACN_PID[12] = {
    'A', 'S', 'C', '-', 'E', '1', '.', '1', '7', 0x00, 0x00, 0x00
};

/* --------------------------------------------------------------------------
 * Blackboard State (Single writer: TaskArtNet, multiple readers)
 * -------------------------------------------------------------------------- */
static portMUX_TYPE    s_bb_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t         s_dmx_universe[ARTNET_DMX_CHANNELS];
static artnet_status_t s_status;

static uint16_t        s_failover_timeout_ms = SACN_DEFAULT_TIMEOUT;
static volatile bool   s_net_up = false;
static TaskHandle_t    s_artnet_task = NULL;

/* Static RX buffer for TaskArtNet (zero heap allocation in packet loop) */
static uint8_t         s_rx_buf[SACN_RX_BUF_SIZE];

static inline uint16_t read_be16(const uint8_t *p)
{
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}

static inline uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static inline uint32_t sacn_multicast_addr(uint16_t universe)
{
    /* 239.255.<hi>.<lo> in network byte order */
    return htonl((239UL << 24) | (255UL << 16) | ((uint32_t)(universe >> 8) << 8) | (universe & 0xFF));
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

static bool sacn_join_universe(int sock, uint16_t universe, bool join)
{
    struct ip_mreq mreq = {0};
    mreq.imr_multiaddr.s_addr = sacn_multicast_addr(universe);
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);

    int opt = join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP;
    if (setsockopt(sock, IPPROTO_IP, opt, &mreq, sizeof(mreq)) < 0) {
        ESP_LOGE(TAG, "%s multicast 239.255.%u.%u failed: errno %d",
                 join ? "Join" : "Leave",
                 (unsigned)(universe >> 8), (unsigned)(universe & 0xFF), errno);
        return false;
    }

    ESP_LOGI(TAG, "%s sACN universe %u (239.255.%u.%u)",
             join ? "Joined" : "Left", (unsigned)universe,
             (unsigned)(universe >> 8), (unsigned)(universe & 0xFF));
    return true;
}

static int open_sacn_socket(void)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        ESP_LOGE(TAG, "Failed to create UDP socket: errno %d", errno);
        return -1;
    }

    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct timeval tv = {
        .tv_sec = 0,
        .tv_usec = SACN_RECV_TIMEOUT_MS * 1000,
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

    ESP_LOGI(TAG, "sACN listening on UDP port %d", ARTNET_UDP_PORT);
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
        ESP_LOGW(TAG, "sACN OFFLINE (%s)", reason);
        esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_OFFLINE, NULL, 0, 0);
    }
}

static void close_sacn_socket(int *sock)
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
 * @brief Validate and apply one received E1.31 packet.
 * @return true if a valid data packet for the target universe was applied.
 */
static bool handle_sacn_packet(ssize_t rx_len, const struct sockaddr_in *from_addr,
                               uint16_t target_universe, int64_t now_us,
                               bool *out_became_online, bool *out_terminated)
{
    esp_ip4_addr_t src_ip = { .addr = from_addr->sin_addr.s_addr };
    const uint8_t *p = s_rx_buf;

    *out_became_online = false;
    *out_terminated = false;

    /* --- Root layer --- */
    if (rx_len < 38 ||
        read_be16(&p[0]) != 0x0010 ||
        read_be16(&p[2]) != 0x0000 ||
        memcmp(&p[4], SACN_ACN_PID, sizeof(SACN_ACN_PID)) != 0) {
#if SACN_DEBUG_RX
        ESP_LOGW(TAG, "RX non-sACN UDP packet from " IPSTR " (len=%d)", IP2STR(&src_ip), (int)rx_len);
#endif
        count_dropped();
        return false;
    }

    uint32_t root_vector = read_be32(&p[18]);
    if (root_vector == SACN_VECTOR_ROOT_EXTENDED) {
        /* Universe sync / discovery: not used, ignore silently (not counted as error) */
#if SACN_DEBUG_RX
        ESP_LOGD(TAG, "RX sACN extended packet from " IPSTR " (len=%d)", IP2STR(&src_ip), (int)rx_len);
#endif
        return false;
    }

    if (root_vector != SACN_VECTOR_ROOT_DATA || rx_len < SACN_MIN_PACKET_LEN) {
#if SACN_DEBUG_RX
        ESP_LOGW(TAG, "RX sACN dropped from " IPSTR " (rootVector=0x%08lX, len=%d)",
                 IP2STR(&src_ip), (unsigned long)root_vector, (int)rx_len);
#endif
        count_dropped();
        return false;
    }

    /* --- Framing layer --- */
    uint32_t frame_vector = read_be32(&p[40]);
    uint8_t  priority     = p[108];
    uint8_t  sequence     = p[111];
    uint8_t  options      = p[112];
    uint16_t universe     = read_be16(&p[113]);

    /* --- DMP layer --- */
    uint8_t  dmp_vector   = p[117];
    uint8_t  addr_type    = p[118];
    uint16_t prop_count   = read_be16(&p[123]);   /* START code + slots */
    uint8_t  start_code   = p[125];
    uint16_t dmx_len      = (prop_count > 0) ? (uint16_t)(prop_count - 1) : 0;

    if (universe != target_universe) {
#if SACN_DEBUG_RX
        ESP_LOGW(TAG, "RX sACN other universe from " IPSTR " (universe=%u target=%u)",
                 IP2STR(&src_ip), (unsigned)universe, (unsigned)target_universe);
#endif
        count_dropped();
        return false;
    }

    if (frame_vector != SACN_VECTOR_FRAME_DATA ||
        dmp_vector != SACN_VECTOR_DMP_SET_PROP ||
        addr_type != SACN_DMP_ADDR_DATA_TYPE ||
        prop_count < 1 ||
        dmx_len > ARTNET_DMX_CHANNELS ||
        (SACN_MIN_PACKET_LEN + (ssize_t)dmx_len) > rx_len) {
#if SACN_DEBUG_RX
        ESP_LOGW(TAG, "RX sACN malformed from " IPSTR " (frameVec=0x%08lX dmpVec=0x%02X type=0x%02X count=%u len=%d)",
                 IP2STR(&src_ip), (unsigned long)frame_vector, (unsigned)dmp_vector,
                 (unsigned)addr_type, (unsigned)prop_count, (int)rx_len);
#endif
        count_dropped();
        return false;
    }

    if (options & SACN_OPT_STREAM_TERMINATED) {
#if SACN_DEBUG_RX
        ESP_LOGI(TAG, "RX sACN stream terminated by " IPSTR, IP2STR(&src_ip));
#endif
        *out_terminated = true;
        return false;
    }

    if ((options & SACN_OPT_PREVIEW_DATA) || start_code != 0x00) {
#if SACN_DEBUG_RX
        ESP_LOGD(TAG, "RX sACN ignored from " IPSTR " (options=0x%02X startCode=0x%02X)",
                 IP2STR(&src_ip), (unsigned)options, (unsigned)start_code);
#endif
        count_dropped();
        return false;
    }

    /* E1.31 6.7.2: discard out-of-order packets (sequence diff in (-20, 0]) */
    bool online_now;
    uint8_t last_seq;
    taskENTER_CRITICAL(&s_bb_mux);
    online_now = s_status.online;
    last_seq = s_status.sequence;
    taskEXIT_CRITICAL(&s_bb_mux);

    if (online_now) {
        int8_t diff = (int8_t)(sequence - last_seq);
        if (diff <= 0 && diff > -20) {
#if SACN_DEBUG_RX
            ESP_LOGW(TAG, "RX sACN out-of-order from " IPSTR " (seq=%u last=%u)",
                     IP2STR(&src_ip), (unsigned)sequence, (unsigned)last_seq);
#endif
            count_dropped();
            return false;
        }
    }

    /* --- Apply to blackboard --- */
    taskENTER_CRITICAL(&s_bb_mux);
    memcpy(s_dmx_universe, &p[126], dmx_len);
    if (dmx_len < ARTNET_DMX_CHANNELS) {
        memset(&s_dmx_universe[dmx_len], 0, ARTNET_DMX_CHANNELS - dmx_len);
    }
    *out_became_online = !s_status.online;
    s_status.dmx_len = dmx_len;
    s_status.sequence = sequence;
    s_status.priority = priority;
    s_status.online = true;
    s_status.last_rx_us = now_us;
    s_status.rx_dmx_packets++;
    s_status.source_ip = src_ip;
    memcpy(s_status.source_name, &p[44], ARTNET_SOURCE_NAME_LEN);
    s_status.source_name[ARTNET_SOURCE_NAME_LEN - 1] = '\0';
    taskEXIT_CRITICAL(&s_bb_mux);

#if SACN_DEBUG_RX
    ESP_LOGI(TAG, "RX sACN from " IPSTR " (universe=%u, prio=%u, seq=%u, len=%u, ch1..4=[%u,%u,%u,%u])",
             IP2STR(&src_ip), (unsigned)universe, (unsigned)priority, (unsigned)sequence,
             (unsigned)dmx_len,
             (dmx_len > 0) ? (unsigned)p[126] : 0U,
             (dmx_len > 1) ? (unsigned)p[127] : 0U,
             (dmx_len > 2) ? (unsigned)p[128] : 0U,
             (dmx_len > 3) ? (unsigned)p[129] : 0U);
#endif

    return true;
}

static void artnet_task(void *arg)
{
    (void)arg;

    int sock = -1;
    uint16_t joined_universe = 0;
    uint32_t fps_counter = 0;
    uint32_t stats_seconds = 0;
    (void)stats_seconds;
    int64_t fps_window_start_us = esp_timer_get_time();

    ESP_LOGI(TAG, "TaskArtNet (sACN) started on Core %d", xPortGetCoreID());

    while (1) {
        if (!s_net_up) {
            if (sock >= 0) {
                close_sacn_socket(&sock);
                joined_universe = 0;
            }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            continue;
        }

        if (sock < 0) {
            sock = open_sacn_socket();
            if (sock < 0) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            joined_universe = 0;
            fps_counter = 0;
            fps_window_start_us = esp_timer_get_time();
        }

        /* (Re-)join multicast group if the configured universe changed */
        uint16_t target_universe;
        taskENTER_CRITICAL(&s_bb_mux);
        target_universe = s_status.universe;
        taskEXIT_CRITICAL(&s_bb_mux);

        if (target_universe != joined_universe) {
            if (joined_universe != 0) {
                sacn_join_universe(sock, joined_universe, false);
                go_offline("universe changed");
            }
            if (sacn_join_universe(sock, target_universe, true)) {
                bool first = (joined_universe == 0);
                joined_universe = target_universe;
                if (first) {
                    esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_STARTED, NULL, 0, 0);
                }
            } else {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }

        struct sockaddr_in from_addr;
        socklen_t from_len = sizeof(from_addr);
        ssize_t rx_len = recvfrom(sock, s_rx_buf, sizeof(s_rx_buf), 0,
                                  (struct sockaddr *)&from_addr, &from_len);

        int64_t now_us = esp_timer_get_time();

        if (rx_len > 0) {
            bool became_online = false;
            bool terminated = false;

            if (handle_sacn_packet(rx_len, &from_addr, target_universe, now_us,
                                   &became_online, &terminated)) {
                fps_counter++;

                if (became_online) {
                    esp_ip4_addr_t src_ip = { .addr = from_addr.sin_addr.s_addr };
                    ESP_LOGI(TAG, "sACN ONLINE (universe %u, src=" IPSTR ", name='%.63s')",
                             (unsigned)target_universe, IP2STR(&src_ip), (const char *)&s_rx_buf[44]);
                    esp_event_post(ARTNET_EVENTS, ARTNET_EVENT_ONLINE,
                                   &src_ip, sizeof(src_ip), 0);
                }
            } else if (terminated) {
                go_offline("stream terminated");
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

#if SACN_STATS_INTERVAL_S > 0
            if (++stats_seconds >= SACN_STATS_INTERVAL_S) {
                stats_seconds = 0;
                artnet_status_t st;
                artnet_get_status(&st);
                if (st.online) {
                    ESP_LOGI(TAG, "sACN stats: universe=%u src=" IPSTR " fps=%lu rx=%lu dropped=%lu ch1..4=[%u,%u,%u,%u]",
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

    s_status.universe = (cfg.artnet_universe >= SACN_UNIVERSE_MIN && cfg.artnet_universe <= SACN_UNIVERSE_MAX)
                        ? cfg.artnet_universe : 1;
    s_failover_timeout_ms = (cfg.failover_timeout_ms >= 100) ? cfg.failover_timeout_ms : SACN_DEFAULT_TIMEOUT;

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

    ESP_LOGI(TAG, "Initialized sACN/E1.31 (Core 0, universe=%u, failover=%u ms)",
             (unsigned)s_status.universe, (unsigned)s_failover_timeout_ms);
    return ESP_OK;
}

esp_err_t artnet_set_universe(uint16_t universe_1_based)
{
    if (universe_1_based < SACN_UNIVERSE_MIN || universe_1_based > SACN_UNIVERSE_MAX) {
        return ESP_ERR_INVALID_ARG;
    }

    taskENTER_CRITICAL(&s_bb_mux);
    s_status.universe = universe_1_based;
    taskEXIT_CRITICAL(&s_bb_mux);

    ESP_LOGI(TAG, "Universe set to %u", (unsigned)universe_1_based);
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
