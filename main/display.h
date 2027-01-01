// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_lcd_types.h"
#include "lvgl.h"
#include "board_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Helper macro to pack 8-bit R, G, B into 16-bit RGB565
 */
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

/**
 * @brief Initialize the board display panel, backlight, and touch controller.
 *
 * @param[out] out_panel Optional pointer to receive the `esp_lcd_panel_handle_t`
 * @return ESP_OK on success
 */
esp_err_t display_init(esp_lcd_panel_handle_t *out_panel);

/**
 * @brief Initialize LVGL 9.x, bind the board display and touch input,
 *        and start the LVGL background task.
 *
 * @return ESP_OK on success
 */
esp_err_t display_lvgl_init(void);

/**
 * @brief Acquire the LVGL mutex before calling LVGL APIs from outside the LVGL task.
 *
 * @param[in] timeout_ms Maximum time to wait in ms (use UINT32_MAX to wait forever)
 * @return true if lock was acquired
 */
bool display_lvgl_lock(uint32_t timeout_ms);

/**
 * @brief Release the LVGL mutex.
 */
void display_lvgl_unlock(void);

/**
 * @brief Get the initialized `esp_lcd_panel_handle_t`.
 */
esp_lcd_panel_handle_t display_get_panel_handle(void);

/**
 * @brief Set the display backlight brightness (0% - 100%).
 */
esp_err_t display_set_brightness(uint8_t brightness_percent);

/**
 * @brief Fill a rectangular region on the display with a solid RGB565 color.
 */
esp_err_t display_fill_rect(int x, int y, int w, int h, uint16_t color_rgb565);

/**
 * @brief Fill the entire 480x480 screen with a solid RGB565 color.
 */
esp_err_t display_fill_screen(uint16_t color_rgb565);

/**
 * @brief Poll the GT911 capacitive touch controller.
 *
 * @param[out] x       Touch X coordinate (0..479) when pressed
 * @param[out] y       Touch Y coordinate (0..479) when pressed
 * @param[out] pressed True if at least one touch point is active
 * @return ESP_OK on success
 */
esp_err_t display_touch_read(uint16_t *x, uint16_t *y, bool *pressed);

#ifdef __cplusplus
}
#endif
