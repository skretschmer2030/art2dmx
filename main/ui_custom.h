// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#ifndef UI_CUSTOM_H
#define UI_CUSTOM_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Apply runtime LVGL styles that EEZ Studio does not expose directly
 *        (such as internal LVGL 9 tabview tab-bar and tab-button states).
 */
void ui_custom_init(void);

/**
 * @brief Refresh all 12 SceneButton labels and active border highlight.
 */
void ui_custom_update_scene_buttons(void);

/**
 * @brief Capture staging snapshot and open the Store Scene modal for slot (0..11).
 */
void ui_custom_open_scene_store_modal(uint8_t slot);

/**
 * @brief Show or hide the Store Scene modal on-screen keyboard and adjust modal alignment.
 */
void ui_custom_show_main_keyboard(bool show);

/**
 * @brief Delete/clear the currently opened scene slot in the Store Scene modal and close the modal.
 */
void ui_custom_delete_staged_scene(void);

#ifdef __cplusplus
}
#endif

#endif // UI_CUSTOM_H
