#include "dmx_engine.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "scene_manager.h"

static const char *TAG = "dmx_engine";

#define DMX_UART_NUM        UART_NUM_1
#define DMX_TX_PIN          GPIO_NUM_40     /* Pin 6 (L1) on rear 2x4 header */
#define DMX_DE_PIN          GPIO_NUM_2      /* Pin 7 (L2) on rear 2x4 header (HIGH = TX) */

#define DMX_FRAME_SIZE      (1 + DMX_UNIVERSE_SIZE) /* Start Code 0x00 + 512 channels */
#define DMX_PERIOD_MS       25              /* 40 Hz */
#define DMX_BREAK_US        100             /* >= 88 us per DMX512-A */
#define DMX_MAB_US          12              /* >= 8 us per DMX512-A */

static uint8_t      s_tx_frame[DMX_FRAME_SIZE];
static TaskHandle_t s_dmx_task = NULL;
static volatile uint32_t s_frame_count = 0;

static void dmx_out_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "TaskDmxOut started on Core %d (40 Hz, TX=GPIO%d, DE=GPIO%d)",
             xPortGetCoreID(), (int)DMX_TX_PIN, (int)DMX_DE_PIN);

    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period_ticks = pdMS_TO_TICKS(DMX_PERIOD_MS);

    while (1) {
        /* 1. Compose latest 512-channel frame (sACN live / standalone / fade / blackout) */
        s_tx_frame[0] = 0x00;
        scene_manager_render_frame(&s_tx_frame[1]);

        /* 2. Hardware Break: force TX line LOW (SPACE) for 100 us */
        uart_set_line_inverse(DMX_UART_NUM, UART_SIGNAL_TXD_INV);
        esp_rom_delay_us(DMX_BREAK_US);

        /* 3. Mark-After-Break (MAB): restore TX line HIGH (MARK) for 12 us */
        uart_set_line_inverse(DMX_UART_NUM, UART_SIGNAL_INV_DISABLE);
        esp_rom_delay_us(DMX_MAB_US);

        /* 4. Transmit Start Code + 512 channels at 250 kBd 8N2 (~22.6 ms) */
        uart_write_bytes(DMX_UART_NUM, s_tx_frame, DMX_FRAME_SIZE);
        uart_wait_tx_done(DMX_UART_NUM, pdMS_TO_TICKS(DMX_PERIOD_MS));

        s_frame_count++;

        /* 5. Align next frame to strict 25 ms (40 Hz) period */
        vTaskDelayUntil(&last_wake, period_ticks);
    }
}

esp_err_t dmx_engine_init(void)
{
    if (s_dmx_task != NULL) {
        return ESP_OK;
    }

    memset(s_tx_frame, 0, sizeof(s_tx_frame));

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

    uart_config_t uart_cfg = {
        .baud_rate  = 250000,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_2,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(uart_param_config(DMX_UART_NUM, &uart_cfg), TAG, "uart_param_config failed");
    ESP_RETURN_ON_ERROR(uart_set_pin(DMX_UART_NUM, DMX_TX_PIN, UART_PIN_NO_CHANGE,
                                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE),
                        TAG, "uart_set_pin failed");
    ESP_RETURN_ON_ERROR(uart_driver_install(DMX_UART_NUM, 256, 1024, 0, NULL, 0),
                        TAG, "uart_driver_install failed");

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
