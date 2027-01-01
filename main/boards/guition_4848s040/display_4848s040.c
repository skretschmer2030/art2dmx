// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "display.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

static const char *TAG = "display";

static esp_lcd_panel_handle_t s_panel_handle = NULL;
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_gt911_dev = NULL;
static uint16_t s_line_buf[DISPLAY_WIDTH];

static SemaphoreHandle_t s_lvgl_mutex = NULL;
static lv_display_t *s_lvgl_disp = NULL;
static lv_indev_t *s_lvgl_touch_indev = NULL;

/* --------------------------------------------------------------------------
 * ST7701S 3-Wire 9-Bit SPI Initialization (Bit-banged on CS=39, SCK=48, SDA=47)
 * -------------------------------------------------------------------------- */

typedef struct {
    uint8_t cmd;
    const uint8_t *data;
    uint8_t data_bytes;
    uint16_t delay_ms;
} st7701_init_cmd_t;

static void spi_3wire_write_9bit(uint8_t dc_bit, uint8_t val)
{
    // First bit is D/C (0 = command, 1 = data)
    gpio_set_level(DISPLAY_PIN_SPI_SCK, 0);
    gpio_set_level(DISPLAY_PIN_SPI_SDA, dc_bit ? 1 : 0);
    esp_rom_delay_us(1);
    gpio_set_level(DISPLAY_PIN_SPI_SCK, 1);
    esp_rom_delay_us(1);

    // Next 8 bits MSB first
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(DISPLAY_PIN_SPI_SCK, 0);
        gpio_set_level(DISPLAY_PIN_SPI_SDA, (val >> i) & 0x01);
        esp_rom_delay_us(1);
        gpio_set_level(DISPLAY_PIN_SPI_SCK, 1);
        esp_rom_delay_us(1);
    }
}

static void st7701_send_cmd(uint8_t cmd, const uint8_t *data, size_t len)
{
    gpio_set_level(DISPLAY_PIN_SPI_CS, 0);
    esp_rom_delay_us(1);

    spi_3wire_write_9bit(0, cmd);
    for (size_t i = 0; i < len; i++) {
        spi_3wire_write_9bit(1, data[i]);
    }

    esp_rom_delay_us(1);
    gpio_set_level(DISPLAY_PIN_SPI_CS, 1);
    esp_rom_delay_us(2);
}

// Initialization sequence for Guition ESP32-4848S040 (4.0" 480x480 ST7701S IPS)
static const st7701_init_cmd_t s_st7701_init_cmds[] = {
    // Command2 BK0
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, (const uint8_t[]){0x3B, 0x00}, 2, 0},
    {0xC1, (const uint8_t[]){0x0D, 0x02}, 2, 0},
    {0xC2, (const uint8_t[]){0x31, 0x05}, 2, 0},
    {0xCD, (const uint8_t[]){0x00}, 1, 0},
    // Positive Voltage Gamma Control
    {0xB0, (const uint8_t[]){0x00, 0x11, 0x18, 0x0E, 0x11, 0x06, 0x07, 0x08,
                             0x07, 0x22, 0x04, 0x12, 0x0F, 0xAA, 0x31, 0x18}, 16, 0},
    // Negative Voltage Gamma Control
    {0xB1, (const uint8_t[]){0x00, 0x11, 0x19, 0x0E, 0x12, 0x07, 0x08, 0x08,
                             0x08, 0x22, 0x04, 0x12, 0x0F, 0xAA, 0x31, 0x18}, 16, 0},

    // Command2 BK1
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, (const uint8_t[]){0x60}, 1, 0},
    {0xB1, (const uint8_t[]){0x32}, 1, 0},
    {0xB2, (const uint8_t[]){0x07}, 1, 0},
    {0xB3, (const uint8_t[]){0x80}, 1, 0},
    {0xB5, (const uint8_t[]){0x49}, 1, 0},
    {0xB7, (const uint8_t[]){0x85}, 1, 0},
    {0xB8, (const uint8_t[]){0x21}, 1, 0},
    {0xC1, (const uint8_t[]){0x78}, 1, 0},
    {0xC2, (const uint8_t[]){0x78}, 1, 0},

    // GIP Timing Control
    {0xE0, (const uint8_t[]){0x00, 0x1B, 0x02}, 3, 0},
    {0xE1, (const uint8_t[]){0x08, 0xA0, 0x00, 0x00, 0x07, 0xA0, 0x00, 0x00,
                             0x00, 0x44, 0x44}, 11, 0},
    {0xE2, (const uint8_t[]){0x11, 0x11, 0x44, 0x44, 0xED, 0xA0, 0x00, 0x00,
                             0xEC, 0xA0, 0x00, 0x00}, 12, 0},
    {0xE3, (const uint8_t[]){0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0xE4, (const uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE5, (const uint8_t[]){0x0A, 0xE9, 0xD8, 0xA0, 0x0C, 0xEB, 0xD8, 0xA0,
                             0x0E, 0xED, 0xD8, 0xA0, 0x10, 0xEF, 0xD8, 0xA0}, 16, 0},
    {0xE6, (const uint8_t[]){0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0xE7, (const uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE8, (const uint8_t[]){0x09, 0xE8, 0xD8, 0xA0, 0x0B, 0xEA, 0xD8, 0xA0,
                             0x0D, 0xEC, 0xD8, 0xA0, 0x0F, 0xEE, 0xD8, 0xA0}, 16, 0},
    {0xEB, (const uint8_t[]){0x02, 0x00, 0xE4, 0xE4, 0x88, 0x00, 0x40}, 7, 0},
    {0xEC, (const uint8_t[]){0x3C, 0x00}, 2, 0},
    {0xED, (const uint8_t[]){0xAB, 0x89, 0x76, 0x54, 0x02, 0xFF, 0xFF, 0xFF,
                             0xFF, 0xFF, 0xFF, 0x20, 0x45, 0x67, 0x98, 0xBA}, 16, 0},

    // Command2 BK3 / Normal command mode
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xE5, (const uint8_t[]){0xE4}, 1, 0},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x36, (const uint8_t[]){0x00}, 1, 0}, // MADCTL: normal orientation
    {0x3A, (const uint8_t[]){0x60}, 1, 0}, // Pixel format: 16-bit RGB565 on RGB interface
    {0x20, NULL, 0, 0},                    // Display inversion off (use 0x21 if colors appear inverted)
    {0x11, NULL, 0, 120},                  // Sleep Out + 120ms delay
    {0x29, NULL, 0, 20},                   // Display On + 20ms delay
};

static esp_err_t st7701_spi_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << DISPLAY_PIN_SPI_CS) |
                        (1ULL << DISPLAY_PIN_SPI_SCK) |
                        (1ULL << DISPLAY_PIN_SPI_SDA),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io_conf), TAG, "Failed to configure 3-wire SPI GPIOs");

    gpio_set_level(DISPLAY_PIN_SPI_CS, 1);
    gpio_set_level(DISPLAY_PIN_SPI_SCK, 1);
    gpio_set_level(DISPLAY_PIN_SPI_SDA, 1);
    vTaskDelay(pdMS_TO_TICKS(20));

    for (size_t i = 0; i < sizeof(s_st7701_init_cmds) / sizeof(s_st7701_init_cmds[0]); i++) {
        st7701_send_cmd(s_st7701_init_cmds[i].cmd,
                        s_st7701_init_cmds[i].data,
                        s_st7701_init_cmds[i].data_bytes);
        if (s_st7701_init_cmds[i].delay_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(s_st7701_init_cmds[i].delay_ms));
        }
    }

    ESP_LOGI(TAG, "ST7701S initialized via 3-wire SPI");
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * Backlight PWM (LEDC on GPIO 38)
 * -------------------------------------------------------------------------- */

static esp_err_t backlight_init(void)
{
    ledc_timer_config_t timer_conf = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 20000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_conf), TAG, "LEDC timer config failed");

    ledc_channel_config_t ch_conf = {
        .gpio_num = DISPLAY_PIN_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ch_conf), TAG, "LEDC channel config failed");
    return ESP_OK;
}

esp_err_t display_set_brightness(uint8_t brightness_percent)
{
    if (brightness_percent > 100) {
        brightness_percent = 100;
    }
    uint32_t duty = (1023 * brightness_percent) / 100;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty), TAG, "LEDC set duty failed");
    ESP_RETURN_ON_ERROR(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0), TAG, "LEDC update duty failed");
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * GT911 Capacitive Touch Controller (I2C on SDA=19, SCL=45)
 * -------------------------------------------------------------------------- */

#define GT911_REG_PRODUCT_ID        0x8140
#define GT911_REG_STATUS            0x814E
#define GT911_REG_POINT1            0x8150

static esp_err_t gt911_read_reg(uint16_t reg, uint8_t *data, size_t len)
{
    if (!s_gt911_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t reg_buf[2] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF)};
    return i2c_master_transmit_receive(s_gt911_dev, reg_buf, sizeof(reg_buf), data, len, 50);
}

static esp_err_t gt911_write_reg(uint16_t reg, uint8_t val)
{
    if (!s_gt911_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[3] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF), val};
    return i2c_master_transmit(s_gt911_dev, buf, sizeof(buf), 50);
}

static esp_err_t touch_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = TOUCH_PIN_I2C_SDA,
        .scl_io_num = TOUCH_PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_i2c_bus), TAG, "Failed to create I2C bus");

    const uint16_t candidate_addrs[] = {0x5D, 0x14};
    uint16_t found_addr = 0;

    for (size_t i = 0; i < sizeof(candidate_addrs) / sizeof(candidate_addrs[0]); i++) {
        if (i2c_master_probe(s_i2c_bus, candidate_addrs[i], 50) == ESP_OK) {
            found_addr = candidate_addrs[i];
            break;
        }
    }

    if (found_addr == 0) {
        ESP_LOGW(TAG, "GT911 touch controller not detected on I2C (SDA=%d, SCL=%d)",
                 TOUCH_PIN_I2C_SDA, TOUCH_PIN_I2C_SCL);
        return ESP_OK;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = found_addr,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_gt911_dev),
                        TAG, "Failed to add GT911 I2C device");

    uint8_t pid[4] = {0};
    if (gt911_read_reg(GT911_REG_PRODUCT_ID, pid, sizeof(pid)) == ESP_OK) {
        ESP_LOGI(TAG, "GT911 Touch initialized at 0x%02X (Product ID: %c%c%c%c)",
                 found_addr, pid[0], pid[1], pid[2], pid[3]);
    }
    return ESP_OK;
}

esp_err_t display_touch_read(uint16_t *x, uint16_t *y, bool *pressed)
{
    static uint16_t s_cached_x = 0;
    static uint16_t s_cached_y = 0;
    static bool s_cached_pressed = false;

    if (!s_gt911_dev) {
        if (pressed) {
            *pressed = false;
        }
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t status = 0;
    esp_err_t err = gt911_read_reg(GT911_REG_STATUS, &status, 1);
    if (err != ESP_OK) {
        if (pressed) {
            *pressed = s_cached_pressed;
        }
        if (x) {
            *x = s_cached_x;
        }
        if (y) {
            *y = s_cached_y;
        }
        return err;
    }

    bool buffer_ready = (status & 0x80) != 0;
    uint8_t touch_cnt = status & 0x0F;

    if (buffer_ready) {
        if (touch_cnt > 0 && touch_cnt <= 5) {
            uint8_t pt[4] = {0};
            if (gt911_read_reg(GT911_REG_POINT1, pt, sizeof(pt)) == ESP_OK) {
                s_cached_x = ((uint16_t)pt[1] << 8) | pt[0];
                s_cached_y = ((uint16_t)pt[3] << 8) | pt[2];
                s_cached_pressed = true;
            }
        } else {
            s_cached_pressed = false;
        }
        // Clear status register to acknowledge touch read
        gt911_write_reg(GT911_REG_STATUS, 0x00);
    }

    if (x) {
        *x = s_cached_x;
    }
    if (y) {
        *y = s_cached_y;
    }
    if (pressed) {
        *pressed = s_cached_pressed;
    }
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * RGB LCD Panel Setup & Drawing Helpers
 * -------------------------------------------------------------------------- */

esp_err_t display_init(esp_lcd_panel_handle_t *out_panel)
{
    ESP_LOGI(TAG, "Initializing Guition ESP32-4848S040 (480x480 RGB565) display...");

    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "Backlight init failed");
    ESP_RETURN_ON_ERROR(st7701_spi_init(), TAG, "ST7701S SPI init failed");

    esp_lcd_rgb_panel_config_t rgb_config = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = 12 * 1000 * 1000,
            .h_res = DISPLAY_WIDTH,
            .v_res = DISPLAY_HEIGHT,
            .hsync_pulse_width = 8,
            .hsync_back_porch = 50,
            .hsync_front_porch = 10,
            .vsync_pulse_width = 8,
            .vsync_back_porch = 20,
            .vsync_front_porch = 10,
            .flags = {
                .hsync_idle_low = 0,
                .vsync_idle_low = 0,
                .de_idle_high = 0,
                .pclk_active_neg = 0,
                .pclk_idle_high = 0,
            },
        },
        .data_width = 16,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 1,
        .bounce_buffer_size_px = DISPLAY_WIDTH * 10,
        .dma_burst_size = 64,
        .hsync_gpio_num = DISPLAY_PIN_HSYNC,
        .vsync_gpio_num = DISPLAY_PIN_VSYNC,
        .de_gpio_num = DISPLAY_PIN_DE,
        .pclk_gpio_num = DISPLAY_PIN_PCLK,
        .disp_gpio_num = -1,
        .data_gpio_nums = {
            DISPLAY_PIN_B0, DISPLAY_PIN_B1, DISPLAY_PIN_B2, DISPLAY_PIN_B3, DISPLAY_PIN_B4,
            DISPLAY_PIN_G0, DISPLAY_PIN_G1, DISPLAY_PIN_G2, DISPLAY_PIN_G3, DISPLAY_PIN_G4, DISPLAY_PIN_G5,
            DISPLAY_PIN_R0, DISPLAY_PIN_R1, DISPLAY_PIN_R2, DISPLAY_PIN_R3, DISPLAY_PIN_R4,
        },
        .flags = {
            .fb_in_psram = 1,
        },
    };

    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&rgb_config, &s_panel_handle), TAG, "Failed to create RGB panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel_handle), TAG, "Failed to reset RGB panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel_handle), TAG, "Failed to init RGB panel");

    // Clear initial framebuffer to black before enabling backlight
    display_fill_screen(RGB565(0, 0, 0));
    ESP_RETURN_ON_ERROR(display_set_brightness(100), TAG, "Failed to enable backlight");

    // Initialize GT911 touch controller
    touch_init();

    if (out_panel) {
        *out_panel = s_panel_handle;
    }

    ESP_LOGI(TAG, "Display initialization complete");
    return ESP_OK;
}

esp_lcd_panel_handle_t display_get_panel_handle(void)
{
    return s_panel_handle;
}

esp_err_t display_fill_rect(int x, int y, int w, int h, uint16_t color_rgb565)
{
    if (!s_panel_handle) {
        return ESP_ERR_INVALID_STATE;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > DISPLAY_WIDTH) {
        w = DISPLAY_WIDTH - x;
    }
    if (y + h > DISPLAY_HEIGHT) {
        h = DISPLAY_HEIGHT - y;
    }
    if (w <= 0 || h <= 0) {
        return ESP_OK;
    }

    for (int i = 0; i < w; i++) {
        s_line_buf[i] = color_rgb565;
    }

    for (int row = y; row < y + h; row++) {
        esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel_handle, x, row, x + w, row + 1, s_line_buf);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

esp_err_t display_fill_screen(uint16_t color_rgb565)
{
    return display_fill_rect(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, color_rgb565);
}

/* --------------------------------------------------------------------------
 * LVGL 9.x Integration (Display Flush, GT911 Touch Indev, Tick & Task)
 * -------------------------------------------------------------------------- */

#define LVGL_TICK_PERIOD_MS         2
#define LVGL_DRAW_BUF_LINES         80

static void lvgl_tick_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(LVGL_TICK_PERIOD_MS);
}

static void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (s_panel_handle) {
        esp_lcd_panel_draw_bitmap(s_panel_handle,
                                  area->x1,
                                  area->y1,
                                  area->x2 + 1,
                                  area->y2 + 1,
                                  px_map);
    }
    lv_display_flush_ready(disp);
}

static void lvgl_touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    uint16_t tx = 0;
    uint16_t ty = 0;
    bool pressed = false;

    display_touch_read(&tx, &ty, &pressed);
    data->point.x = tx;
    data->point.y = ty;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

bool display_lvgl_lock(uint32_t timeout_ms)
{
    if (!s_lvgl_mutex) {
        return false;
    }
    TickType_t ticks = (timeout_ms == UINT32_MAX) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(s_lvgl_mutex, ticks) == pdTRUE;
}

void display_lvgl_unlock(void)
{
    if (s_lvgl_mutex) {
        xSemaphoreGiveRecursive(s_lvgl_mutex);
    }
}

static void lvgl_port_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "LVGL task started");

    while (1) {
        uint32_t delay_ms = 10;
        if (display_lvgl_lock(UINT32_MAX)) {
            delay_ms = lv_timer_handler();
            display_lvgl_unlock();
        }
        if (delay_ms < 5) {
            delay_ms = 5;
        } else if (delay_ms > 50) {
            delay_ms = 50;
        }
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

esp_err_t display_lvgl_init(void)
{
    if (!s_panel_handle) {
        ESP_RETURN_ON_ERROR(display_init(NULL), TAG, "display_init failed");
    }

    lv_init();
    s_lvgl_mutex = xSemaphoreCreateRecursiveMutex();
    ESP_RETURN_ON_FALSE(s_lvgl_mutex != NULL, ESP_ERR_NO_MEM, TAG, "Failed to create LVGL mutex");

    // Create 2ms periodic timer for lv_tick_inc
    const esp_timer_create_args_t tick_timer_args = {
        .callback = &lvgl_tick_cb,
        .name = "lvgl_tick",
    };
    esp_timer_handle_t tick_timer = NULL;
    ESP_RETURN_ON_ERROR(esp_timer_create(&tick_timer_args, &tick_timer), TAG, "Failed to create LVGL tick timer");
    ESP_RETURN_ON_ERROR(esp_timer_start_periodic(tick_timer, LVGL_TICK_PERIOD_MS * 1000),
                        TAG, "Failed to start LVGL tick timer");

    // Create LVGL 9 display and allocate double draw buffers in PSRAM
    s_lvgl_disp = lv_display_create(DISPLAY_WIDTH, DISPLAY_HEIGHT);
    lv_display_set_color_format(s_lvgl_disp, LV_COLOR_FORMAT_RGB565);

    size_t draw_buf_bytes = DISPLAY_WIDTH * LVGL_DRAW_BUF_LINES * sizeof(uint16_t);
    void *buf1 = heap_caps_malloc(draw_buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    void *buf2 = heap_caps_malloc(draw_buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(buf1 && buf2, ESP_ERR_NO_MEM, TAG, "Failed to allocate LVGL draw buffers in PSRAM");

    lv_display_set_buffers(s_lvgl_disp, buf1, buf2, draw_buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_lvgl_disp, lvgl_flush_cb);

    // Register GT911 touch as LVGL pointer input device
    s_lvgl_touch_indev = lv_indev_create();
    lv_indev_set_type(s_lvgl_touch_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_lvgl_touch_indev, lvgl_touch_read_cb);

    // Spawn LVGL background worker task pinned to Core 1
    BaseType_t ok = xTaskCreatePinnedToCore(lvgl_port_task, "lvgl_task", 8192, NULL, 5, NULL, 1);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "Failed to create LVGL task");

    ESP_LOGI(TAG, "LVGL %d.%d.%d initialized (%dx%d RGB565)",
             lv_version_major(), lv_version_minor(), lv_version_patch(),
             DISPLAY_WIDTH, DISPLAY_HEIGHT);
    return ESP_OK;
}
