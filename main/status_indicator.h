// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the Top-bar sACN/Art-Net StatusLed & StatusLabel controller.
 *        Must be called under display_lvgl_lock() after ui_init().
 */
void status_indicator_init(void);

#ifdef __cplusplus
}
#endif
