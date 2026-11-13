#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_lcd_types.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Guition ESP32-4848S040 Display Specifications (4.0" 480x480 Square IPS)
 */
#define DISPLAY_WIDTH               480
#define DISPLAY_HEIGHT              480

/**
 * @brief ST7701S 3-Wire 9-bit SPI Initialization Pins
 */
#define DISPLAY_PIN_SPI_CS          39
#define DISPLAY_PIN_SPI_SCK         48
#define DISPLAY_PIN_SPI_SDA         47

/**
 * @brief 16-bit RGB Parallel Interface Pins (RGB565)
 */
#define DISPLAY_PIN_HSYNC           16
#define DISPLAY_PIN_VSYNC           17
#define DISPLAY_PIN_DE              18
#define DISPLAY_PIN_PCLK            21

// Blue [B0..B4]
#define DISPLAY_PIN_B0              4
#define DISPLAY_PIN_B1              5
#define DISPLAY_PIN_B2              6
#define DISPLAY_PIN_B3              7
#define DISPLAY_PIN_B4              15

// Green [G0..G5]
#define DISPLAY_PIN_G0              8
#define DISPLAY_PIN_G1              20
#define DISPLAY_PIN_G2              3
#define DISPLAY_PIN_G3              46
#define DISPLAY_PIN_G4              9
#define DISPLAY_PIN_G5              10

// Red [R0..R4]
#define DISPLAY_PIN_R0              11
#define DISPLAY_PIN_R1              12
#define DISPLAY_PIN_R2              13
#define DISPLAY_PIN_R3              14
#define DISPLAY_PIN_R4              0

/**
 * @brief Backlight PWM Pin
 */
#define DISPLAY_PIN_BL              38

/**
 * @brief GT911 Capacitive Touch I2C Pins
 */
#define TOUCH_PIN_I2C_SDA           19
#define TOUCH_PIN_I2C_SCL           45

/**
 * @brief Helper macro to pack 8-bit R, G, B into 16-bit RGB565
 */
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

/**
 * @brief Initialize the ST7701S RGB panel, backlight, and GT911 touch controller.
 *
 * @param[out] out_panel Optional pointer to receive the `esp_lcd_panel_handle_t`
 * @return ESP_OK on success
 */
esp_err_t display_init(esp_lcd_panel_handle_t *out_panel);

/**
 * @brief Initialize LVGL 9.x, bind the 480x480 RGB display and GT911 touch input,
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
