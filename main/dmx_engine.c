// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "dmx_engine.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "soc/gpio_sig_map.h"
#include "soc/gpio_struct.h"

#include "esp_timer.h"
#include "board_config.h"
#include "artnet.h"
#include "scene_manager.h"

static const char *TAG = "dmx_engine";

/* Set to 1 to measure UDP-to-DMX-Break latency, DMX frame interval, and ch1 step smoothness */
#define DMX_TIMING_PROBE    0
#define DMX_PROBE_FRAMES    120             /* Log summary every 120 DMX frames (~3-4 s) */

#define DMX_FRAME_SIZE      (1 + DMX_UNIVERSE_SIZE) /* Start Code 0x00 + 512 channels */
#define DMX_PERIOD_MS       25              /* 40 Hz */
#define DMX_BREAK_US        100             /* >= 88 us per DMX512-A */
#define DMX_MAB_US          12              /* >= 8 us per DMX512-A */

static uint8_t      s_tx_frame[DMX_FRAME_SIZE];
static TaskHandle_t s_dmx_task = NULL;
static volatile uint32_t s_frame_count = 0;
static portMUX_TYPE s_break_mux = portMUX_INITIALIZER_UNLOCKED;

void dmx_engine_notify_new_frame(void)
{
    if (s_dmx_task != NULL) {
        xTaskNotifyGive(s_dmx_task);
    }
}

static void dmx_out_task(void *arg)
{
    (void)arg;

#if DMX_HAS_DE_PIN
    ESP_LOGI(TAG, "TaskDmxOut started on Core %d (40 Hz, TX=GPIO%d, DE=GPIO%d)",
             xPortGetCoreID(), (int)DMX_TX_PIN, (int)DMX_DE_PIN);
#else
    ESP_LOGI(TAG, "TaskDmxOut started on Core %d (40 Hz, TX=GPIO%d, auto-direction)",
             xPortGetCoreID(), (int)DMX_TX_PIN);
#endif

    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period_ticks = pdMS_TO_TICKS(DMX_PERIOD_MS);

#if DMX_TIMING_PROBE
    int64_t  prev_break_us = 0;
    uint32_t last_seen_pkt_id = 0;
    uint32_t probe_frames = 0;
    uint32_t dt_min_us = UINT32_MAX, dt_max_us = 0;
    uint64_t dt_sum_us = 0;
    uint32_t lat_count = 0, lat_min_us = UINT32_MAX, lat_max_us = 0;
    uint64_t lat_sum_us = 0;
    uint32_t repeat_frames = 0;
    uint8_t  prev_ch1 = 0;
    bool     has_prev_ch1 = false;
    uint8_t  ch1_max_step = 0;
    uint32_t ch1_changes = 0;
#endif

    while (1) {
        /* 1. Compose latest 512-channel frame (Art-Net live / standalone / fade / blackout) */
        s_tx_frame[0] = 0x00;
        scene_manager_render_frame(&s_tx_frame[1]);

#if DMX_TIMING_PROBE
        int64_t rx_us = 0;
        uint32_t pkt_id = 0;
        artnet_get_last_rx_timing(&rx_us, &pkt_id);
        int64_t break_start_us = esp_timer_get_time();
#endif

        /* 2. Hardware Break (100 us LOW) + Mark-After-Break (12 us HIGH)
         *    Protected by spinlock on Core 0 so Wi-Fi/LwIP interrupts cannot stretch Break/MAB. */
        taskENTER_CRITICAL(&s_break_mux);
        GPIO.func_out_sel_cfg[DMX_TX_PIN].inv_sel = 1;
        esp_rom_delay_us(DMX_BREAK_US);
        GPIO.func_out_sel_cfg[DMX_TX_PIN].inv_sel = 0;
        esp_rom_delay_us(DMX_MAB_US);
        taskEXIT_CRITICAL(&s_break_mux);

        /* 3. Transmit Start Code + 512 channels at 250 kBd 8N2 (~22.67 ms) */
        uart_write_bytes(DMX_UART_NUM, s_tx_frame, DMX_FRAME_SIZE);
        uart_wait_tx_done(DMX_UART_NUM, pdMS_TO_TICKS(50));

        s_frame_count++;

#if DMX_TIMING_PROBE
        if (prev_break_us > 0) {
            uint32_t dt = (uint32_t)(break_start_us - prev_break_us);
            if (dt < dt_min_us) dt_min_us = dt;
            if (dt > dt_max_us) dt_max_us = dt;
            dt_sum_us += dt;
        }
        prev_break_us = break_start_us;

        if (pkt_id != 0 && pkt_id != last_seen_pkt_id && break_start_us >= rx_us) {
            uint32_t lat = (uint32_t)(break_start_us - rx_us);
            if (lat < lat_min_us) lat_min_us = lat;
            if (lat > lat_max_us) lat_max_us = lat;
            lat_sum_us += lat;
            lat_count++;
            last_seen_pkt_id = pkt_id;
        } else if (pkt_id != 0) {
            repeat_frames++;
        }

        uint8_t ch1 = s_tx_frame[1];
        if (has_prev_ch1) {
            uint8_t step = (ch1 >= prev_ch1) ? (ch1 - prev_ch1) : (prev_ch1 - ch1);
            if (step > 0) {
                ch1_changes++;
                if (step > ch1_max_step) ch1_max_step = step;
            }
        }
        prev_ch1 = ch1;
        has_prev_ch1 = true;

        if (++probe_frames >= DMX_PROBE_FRAMES) {
            uint32_t dt_avg = (probe_frames > 0) ? (uint32_t)(dt_sum_us / probe_frames) : 0;
            uint32_t lat_avg = (lat_count > 0) ? (uint32_t)(lat_sum_us / lat_count) : 0;
            ESP_LOGI(TAG,
                     "[PROBE-DMX] frames=%lu dmx_dt_ms(min/avg/max)=%.2f/%.2f/%.2f "
                     "rx_to_break_ms(min/avg/max)=%.2f/%.2f/%.2f new_pkts=%lu repeats=%lu "
                     "ch1=%u(changes=%lu,max_step=%u)",
                     (unsigned long)probe_frames,
                     (dt_min_us == UINT32_MAX) ? 0.0 : ((double)dt_min_us / 1000.0),
                     (double)dt_avg / 1000.0,
                     (double)dt_max_us / 1000.0,
                     (lat_min_us == UINT32_MAX) ? 0.0 : ((double)lat_min_us / 1000.0),
                     (double)lat_avg / 1000.0,
                     (double)lat_max_us / 1000.0,
                     (unsigned long)lat_count,
                     (unsigned long)repeat_frames,
                     (unsigned)ch1,
                     (unsigned long)ch1_changes,
                     (unsigned)ch1_max_step);

            probe_frames = 0;
            dt_min_us = UINT32_MAX;
            dt_max_us = 0;
            dt_sum_us = 0;
            lat_count = 0;
            lat_min_us = UINT32_MAX;
            lat_max_us = 0;
            lat_sum_us = 0;
            repeat_frames = 0;
            ch1_max_step = 0;
            ch1_changes = 0;
        }
#endif

        /* 4. Frame pacing:
         *    - In LIVE_SACN (without active blackout fade): phase-lock to incoming network
         *      packets so a 30 Hz dot2 stream (33.3 ms period + Wi-Fi jitter up to ~65 ms)
         *      never triggers a premature repeat frame that blocks the next incoming packet.
         *      Falls back to 60 ms keep-alive refresh (~12 Hz idle) if no packet arrives.
         *    - In STANDALONE or during a local crossfade/blackout fade: strict 40 Hz (25 ms). */
        scene_manager_state_t sm_state;
        scene_manager_get_state(&sm_state);
        if (sm_state.source_mode == SCENE_SOURCE_LIVE_SACN && !sm_state.is_fading) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60));
            last_wake = xTaskGetTickCount();
        } else {
            ulTaskNotifyTake(pdTRUE, 0);
            vTaskDelayUntil(&last_wake, period_ticks);
        }
    }
}

static void configure_dmx_tx_pin(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_sleep_sel_dis(pin);
    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT);
    gpio_pullup_dis(pin);
    gpio_pulldown_dis(pin);
    gpio_set_drive_capability(pin, GPIO_DRIVE_CAP_3);
    esp_rom_gpio_connect_out_signal(pin, U1TXD_OUT_IDX, false, false);
    gpio_input_enable(pin);
}

esp_err_t dmx_engine_init(void)
{
    if (s_dmx_task != NULL) {
        return ESP_OK;
    }

    memset(s_tx_frame, 0, sizeof(s_tx_frame));

#if DMX_HAS_DE_PIN
    /* Drive MAX485 DE + /RE permanently HIGH for transmit mode */
    gpio_config_t de_cfg = {
        .pin_bit_mask = (1ULL << DMX_DE_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&de_cfg), TAG, "DE GPIO config failed");
    ESP_RETURN_ON_ERROR(gpio_set_level(DMX_DE_PIN, 1), TAG, "DE GPIO set level failed");
#endif

    uart_config_t uart_cfg = {
        .baud_rate  = 250000,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_2,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(uart_driver_install(DMX_UART_NUM, 256, 0, 0, NULL, 0),
                        TAG, "uart_driver_install failed");
    ESP_RETURN_ON_ERROR(uart_param_config(DMX_UART_NUM, &uart_cfg), TAG, "uart_param_config failed");
    ESP_RETURN_ON_ERROR(uart_set_pin(DMX_UART_NUM, DMX_TX_PIN, UART_PIN_NO_CHANGE,
                                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE),
                        TAG, "uart_set_pin failed");

    configure_dmx_tx_pin(DMX_TX_PIN);

    uint32_t baud = 0;
    uart_get_baudrate(DMX_UART_NUM, &baud);
    ESP_LOGI(TAG, "UART1 init on GPIO%d: baud=%lu, func_out_sel=0x%08lx",
             (int)DMX_TX_PIN, (unsigned long)baud,
             (unsigned long)GPIO.func_out_sel_cfg[DMX_TX_PIN].val);

    BaseType_t ok = xTaskCreatePinnedToCore(dmx_out_task, "TaskDmxOut", 4096,
                                            NULL, 5, &s_dmx_task, 0);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create TaskDmxOut");
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

uint32_t dmx_engine_get_frame_count(void)
{
    return s_frame_count;
}

bool dmx_engine_is_running(void)
{
    return s_dmx_task != NULL;
}
