#ifndef UI_CUSTOM_H
#define UI_CUSTOM_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Apply runtime LVGL styles that EEZ Studio does not expose directly
 *        (such as internal LVGL 9 tabview tab-bar and tab-button states).
 */
void ui_custom_init(void);

#ifdef __cplusplus
}
#endif

#endif // UI_CUSTOM_H
