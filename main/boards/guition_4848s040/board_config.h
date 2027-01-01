// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#include "driver/gpio.h"
#include "driver/uart.h"

/**
 * @brief Board identity: Guition ESP32-4848S040 (ESP32-S3, 4.0" 480x480 Square IPS)
 */
#define BOARD_NAME                  "Guition ESP32-4848S040 (ESP32-S3)"

/**
 * @brief Display resolution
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
 * @brief DMX512 Output Pins (UART_NUM_1 on 8-Pin Rear Header H1)
 */
#define DMX_UART_NUM                UART_NUM_1
#define DMX_TX_PIN                  GPIO_NUM_40     /* Pin 6 (L1) on rear 2x4 header */
#define DMX_HAS_DE_PIN              1
#define DMX_DE_PIN                  GPIO_NUM_2      /* Pin 7 (L2) on rear 2x4 header (HIGH = TX) */
