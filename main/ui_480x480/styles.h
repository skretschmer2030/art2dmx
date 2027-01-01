#ifndef EEZ_LVGL_UI_STYLES_H
#define EEZ_LVGL_UI_STYLES_H

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

// Style: screen_dark
lv_style_t *get_style_screen_dark_MAIN_DEFAULT();
void add_style_screen_dark(lv_obj_t *obj);
void remove_style_screen_dark(lv_obj_t *obj);

// Style: top_bar
lv_style_t *get_style_top_bar_MAIN_DEFAULT();
void add_style_top_bar(lv_obj_t *obj);
void remove_style_top_bar(lv_obj_t *obj);

// Style: card_panel
lv_style_t *get_style_card_panel_MAIN_DEFAULT();
void add_style_card_panel(lv_obj_t *obj);
void remove_style_card_panel(lv_obj_t *obj);

// Style: scene_tile
lv_style_t *get_style_scene_tile_MAIN_DEFAULT();
lv_style_t *get_style_scene_tile_MAIN_CHECKED();
lv_style_t *get_style_scene_tile_MAIN_PRESSED();
void add_style_scene_tile(lv_obj_t *obj);
void remove_style_scene_tile(lv_obj_t *obj);

// Style: nav_button
lv_style_t *get_style_nav_button_MAIN_DEFAULT();
lv_style_t *get_style_nav_button_MAIN_PRESSED();
void add_style_nav_button(lv_obj_t *obj);
void remove_style_nav_button(lv_obj_t *obj);

// Style: tabview_dark
lv_style_t *get_style_tabview_dark_MAIN_DEFAULT();
void add_style_tabview_dark(lv_obj_t *obj);
void remove_style_tabview_dark(lv_obj_t *obj);

// Style: tab_dark
lv_style_t *get_style_tab_dark_MAIN_DEFAULT();
void add_style_tab_dark(lv_obj_t *obj);
void remove_style_tab_dark(lv_obj_t *obj);

// Style: switch_dark
lv_style_t *get_style_switch_dark_MAIN_DEFAULT();
lv_style_t *get_style_switch_dark_INDICATOR_DEFAULT();
lv_style_t *get_style_switch_dark_INDICATOR_CHECKED();
lv_style_t *get_style_switch_dark_KNOB_DEFAULT();
void add_style_switch_dark(lv_obj_t *obj);
void remove_style_switch_dark(lv_obj_t *obj);

// Style: keyboard_dark
lv_style_t *get_style_keyboard_dark_MAIN_DEFAULT();
lv_style_t *get_style_keyboard_dark_ITEMS_DEFAULT();
lv_style_t *get_style_keyboard_dark_ITEMS_PRESSED();
lv_style_t *get_style_keyboard_dark_ITEMS_CHECKED();
void add_style_keyboard_dark(lv_obj_t *obj);
void remove_style_keyboard_dark(lv_obj_t *obj);

// Style: spinner_dark
lv_style_t *get_style_spinner_dark_MAIN_DEFAULT();
lv_style_t *get_style_spinner_dark_INDICATOR_DEFAULT();
void add_style_spinner_dark(lv_obj_t *obj);
void remove_style_spinner_dark(lv_obj_t *obj);

// Style: checkbox_dark
lv_style_t *get_style_checkbox_dark_MAIN_DEFAULT();
lv_style_t *get_style_checkbox_dark_INDICATOR_DEFAULT();
lv_style_t *get_style_checkbox_dark_INDICATOR_CHECKED();
void add_style_checkbox_dark(lv_obj_t *obj);
void remove_style_checkbox_dark(lv_obj_t *obj);

// Style: slider_dark
lv_style_t *get_style_slider_dark_MAIN_DEFAULT();
void add_style_slider_dark(lv_obj_t *obj);
void remove_style_slider_dark(lv_obj_t *obj);

#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_STYLES_H*/