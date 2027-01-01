// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "board_config.h"
#include "display.h"
#include "storage_service.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "artnet.h"
#include "scene_manager.h"
#include "dmx_engine.h"
#include "ui.h"
#include "ui_custom.h"

static const char *TAG = "art2dmx";

void app_main(void)
{
    ESP_LOGI(TAG, "art2dmx starting on %s", BOARD_NAME);
    ESP_LOGI(TAG, "PSRAM size: %u bytes", (unsigned)esp_psram_get_size());

    // 1. Initialize NVS + SPIFFS persistence and start TaskStorage on Core 1
    ESP_ERROR_CHECK(storage_service_init());

    // 1b. Initialize Wi-Fi Manager and start TaskWifiMgr on Core 0
    ESP_ERROR_CHECK(wifi_manager_init());

    // 1b2. Initialize minimal HTTP web interface on Core 1
    ESP_ERROR_CHECK(web_server_init());

    // 1c. Initialize Art-Net/sACN UDP receiver and start TaskArtNet on Core 0
    ESP_ERROR_CHECK(artnet_init());

    // 1d. Initialize Scene Manager (state machine, masked crossfader, snapshot staging)
    ESP_ERROR_CHECK(scene_manager_init());

    // 1e. Initialize DMX512 output on UART_NUM_1 and start TaskDmxOut (Core 0, 40 Hz)
    ESP_ERROR_CHECK(dmx_engine_init());

    // 2. Initialize ST7701S RGB panel, GT911 touch, and LVGL 9.x
    ESP_ERROR_CHECK(display_lvgl_init());

    // 3. Apply persisted backlight brightness from NVS
    device_config_t dev_cfg;
    storage_get_device_config(&dev_cfg);
    display_set_brightness(dev_cfg.brightness_percent);

    // 4. Build initial LVGL UI under the LVGL mutex lock
    if (display_lvgl_lock(UINT32_MAX)) {
        ui_init();
        ui_custom_init();
        display_lvgl_unlock();
    }

    ESP_LOGI(TAG, "System ready (NVS + SPIFFS storage active)");

    while (1) {
        if (display_lvgl_lock(50)) {
            ui_tick();
            display_lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
