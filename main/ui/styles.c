#include "styles.h"
#include "images.h"
#include "fonts.h"

#include "ui.h"
#include "screens.h"

//
// Style: screen_dark
//

void init_style_screen_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x242636));
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_screen_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_screen_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void add_style_screen_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_screen_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

void remove_style_screen_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_screen_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

//
// Style: top_bar
//

void init_style_top_bar_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0xa456bf));
    lv_style_set_bg_grad_color(style, lv_color_hex(0xc86cd8));
    lv_style_set_bg_grad_dir(style, LV_GRAD_DIR_HOR);
    lv_style_set_bg_opa(style, 255);
    lv_style_set_radius(style, 0);
    lv_style_set_border_width(style, 0);
};

lv_style_t *get_style_top_bar_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_top_bar_MAIN_DEFAULT(style);
    }
    return style;
};

void add_style_top_bar(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_top_bar_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

void remove_style_top_bar(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_top_bar_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

//
// Style: card_panel
//

void init_style_card_panel_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x2e3146));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_radius(style, 14);
    lv_style_set_border_width(style, 0);
    lv_style_set_shadow_color(style, lv_color_hex(0x141520));
    lv_style_set_shadow_width(style, 20);
    lv_style_set_shadow_ofs_y(style, 4);
    lv_style_set_shadow_opa(style, 140);
};

lv_style_t *get_style_card_panel_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_card_panel_MAIN_DEFAULT(style);
    }
    return style;
};

void add_style_card_panel(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_card_panel_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

void remove_style_card_panel(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_card_panel_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

//
// Style: scene_tile
//

void init_style_scene_tile_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x33374d));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_radius(style, 12);
    lv_style_set_border_color(style, lv_color_hex(0x454a66));
    lv_style_set_border_width(style, 1);
    lv_style_set_border_opa(style, 180);
    lv_style_set_shadow_color(style, lv_color_hex(0x141520));
    lv_style_set_shadow_width(style, 15);
    lv_style_set_shadow_ofs_y(style, 4);
    lv_style_set_shadow_opa(style, 160);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_scene_tile_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_scene_tile_MAIN_DEFAULT(style);
    }
    return style;
};

void init_style_scene_tile_MAIN_CHECKED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x8b63da));
    lv_style_set_bg_grad_color(style, lv_color_hex(0xec4887));
    lv_style_set_bg_grad_dir(style, LV_GRAD_DIR_VER);
    lv_style_set_bg_opa(style, 255);
    lv_style_set_border_color(style, lv_color_hex(0xf48fb1));
    lv_style_set_border_width(style, 1);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_scene_tile_MAIN_CHECKED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_scene_tile_MAIN_CHECKED(style);
    }
    return style;
};

void init_style_scene_tile_MAIN_PRESSED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x8b63da));
    lv_style_set_bg_grad_color(style, lv_color_hex(0xec4887));
    lv_style_set_bg_grad_dir(style, LV_GRAD_DIR_VER);
    lv_style_set_bg_opa(style, 255);
    lv_style_set_border_color(style, lv_color_hex(0xf48fb1));
    lv_style_set_border_width(style, 1);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_scene_tile_MAIN_PRESSED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_scene_tile_MAIN_PRESSED(style);
    }
    return style;
};

void add_style_scene_tile(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_scene_tile_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_scene_tile_MAIN_CHECKED(), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_style(obj, get_style_scene_tile_MAIN_PRESSED(), LV_PART_MAIN | LV_STATE_PRESSED);
};

void remove_style_scene_tile(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_scene_tile_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_scene_tile_MAIN_CHECKED(), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_remove_style(obj, get_style_scene_tile_MAIN_PRESSED(), LV_PART_MAIN | LV_STATE_PRESSED);
};

//
// Style: nav_button
//

void init_style_nav_button_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x7b3fa0));
    lv_style_set_bg_opa(style, 180);
    lv_style_set_radius(style, 8);
    lv_style_set_border_color(style, lv_color_hex(0xe0b0ff));
    lv_style_set_border_width(style, 1);
    lv_style_set_border_opa(style, 120);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_nav_button_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_nav_button_MAIN_DEFAULT(style);
    }
    return style;
};

void init_style_nav_button_MAIN_PRESSED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0xec4887));
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_nav_button_MAIN_PRESSED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_nav_button_MAIN_PRESSED(style);
    }
    return style;
};

void add_style_nav_button(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_nav_button_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_nav_button_MAIN_PRESSED(), LV_PART_MAIN | LV_STATE_PRESSED);
};

void remove_style_nav_button(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_nav_button_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_nav_button_MAIN_PRESSED(), LV_PART_MAIN | LV_STATE_PRESSED);
};

//
// Style: tabview_dark
//

void init_style_tabview_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x2e3146));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_radius(style, 14);
    lv_style_set_border_width(style, 0);
    lv_style_set_shadow_color(style, lv_color_hex(0x141520));
    lv_style_set_shadow_width(style, 20);
    lv_style_set_shadow_ofs_y(style, 4);
    lv_style_set_shadow_opa(style, 140);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_tabview_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_tabview_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void add_style_tabview_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_tabview_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

void remove_style_tabview_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_tabview_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

//
// Style: tab_dark
//

void init_style_tab_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_opa(style, 0);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_tab_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_tab_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void add_style_tab_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_tab_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

void remove_style_tab_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_tab_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

//
// Style: switch_dark
//

void init_style_switch_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x33374d));
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_switch_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_switch_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void init_style_switch_dark_INDICATOR_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x33374d));
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_switch_dark_INDICATOR_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_switch_dark_INDICATOR_DEFAULT(style);
    }
    return style;
};

void init_style_switch_dark_INDICATOR_CHECKED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x8b63da));
    lv_style_set_bg_grad_color(style, lv_color_hex(0xec4887));
    lv_style_set_bg_grad_dir(style, LV_GRAD_DIR_HOR);
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_switch_dark_INDICATOR_CHECKED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_switch_dark_INDICATOR_CHECKED(style);
    }
    return style;
};

void init_style_switch_dark_KNOB_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0xffffff));
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_switch_dark_KNOB_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_switch_dark_KNOB_DEFAULT(style);
    }
    return style;
};

void add_style_switch_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_switch_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_switch_dark_INDICATOR_DEFAULT(), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_switch_dark_INDICATOR_CHECKED(), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_style(obj, get_style_switch_dark_KNOB_DEFAULT(), LV_PART_KNOB | LV_STATE_DEFAULT);
};

void remove_style_switch_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_switch_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_switch_dark_INDICATOR_DEFAULT(), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_switch_dark_INDICATOR_CHECKED(), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_remove_style(obj, get_style_switch_dark_KNOB_DEFAULT(), LV_PART_KNOB | LV_STATE_DEFAULT);
};

//
// Style: keyboard_dark
//

void init_style_keyboard_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x242636));
    lv_style_set_bg_opa(style, 255);
};

lv_style_t *get_style_keyboard_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_keyboard_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void init_style_keyboard_dark_ITEMS_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x33374d));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
    lv_style_set_border_color(style, lv_color_hex(0x454a66));
    lv_style_set_border_width(style, 1);
    lv_style_set_radius(style, 6);
};

lv_style_t *get_style_keyboard_dark_ITEMS_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_keyboard_dark_ITEMS_DEFAULT(style);
    }
    return style;
};

void init_style_keyboard_dark_ITEMS_PRESSED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0xec4887));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_keyboard_dark_ITEMS_PRESSED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_keyboard_dark_ITEMS_PRESSED(style);
    }
    return style;
};

void init_style_keyboard_dark_ITEMS_CHECKED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x8b63da));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_keyboard_dark_ITEMS_CHECKED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_keyboard_dark_ITEMS_CHECKED(style);
    }
    return style;
};

void add_style_keyboard_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_keyboard_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_keyboard_dark_ITEMS_DEFAULT(), LV_PART_ITEMS | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_keyboard_dark_ITEMS_PRESSED(), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_add_style(obj, get_style_keyboard_dark_ITEMS_CHECKED(), LV_PART_ITEMS | LV_STATE_CHECKED);
};

void remove_style_keyboard_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_keyboard_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_keyboard_dark_ITEMS_DEFAULT(), LV_PART_ITEMS | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_keyboard_dark_ITEMS_PRESSED(), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_remove_style(obj, get_style_keyboard_dark_ITEMS_CHECKED(), LV_PART_ITEMS | LV_STATE_CHECKED);
};

//
// Style: spinner_dark
//

void init_style_spinner_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_arc_color(style, lv_color_hex(0x33374d));
    lv_style_set_arc_width(style, 8);
    lv_style_set_arc_opa(style, 255);
};

lv_style_t *get_style_spinner_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_spinner_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void init_style_spinner_dark_INDICATOR_DEFAULT(lv_style_t *style) {
    lv_style_set_arc_color(style, lv_color_hex(0xec4887));
    lv_style_set_arc_width(style, 8);
    lv_style_set_arc_opa(style, 255);
    lv_style_set_arc_rounded(style, true);
};

lv_style_t *get_style_spinner_dark_INDICATOR_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_spinner_dark_INDICATOR_DEFAULT(style);
    }
    return style;
};

void add_style_spinner_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_spinner_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_spinner_dark_INDICATOR_DEFAULT(), LV_PART_INDICATOR | LV_STATE_DEFAULT);
};

void remove_style_spinner_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_spinner_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_spinner_dark_INDICATOR_DEFAULT(), LV_PART_INDICATOR | LV_STATE_DEFAULT);
};

//
// Style: checkbox_dark
//

void init_style_checkbox_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_text_color(style, lv_color_hex(0xffffff));
};

lv_style_t *get_style_checkbox_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_checkbox_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void init_style_checkbox_dark_INDICATOR_DEFAULT(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x33374d));
    lv_style_set_bg_opa(style, 255);
    lv_style_set_border_color(style, lv_color_hex(0x454a66));
    lv_style_set_border_width(style, 2);
    lv_style_set_radius(style, 5);
};

lv_style_t *get_style_checkbox_dark_INDICATOR_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_checkbox_dark_INDICATOR_DEFAULT(style);
    }
    return style;
};

void init_style_checkbox_dark_INDICATOR_CHECKED(lv_style_t *style) {
    lv_style_set_bg_color(style, lv_color_hex(0x8b63da));
    lv_style_set_bg_grad_color(style, lv_color_hex(0xec4887));
    lv_style_set_bg_grad_dir(style, LV_GRAD_DIR_VER);
    lv_style_set_bg_opa(style, 255);
    lv_style_set_border_color(style, lv_color_hex(0xf48fb1));
    lv_style_set_border_width(style, 1);
};

lv_style_t *get_style_checkbox_dark_INDICATOR_CHECKED() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_checkbox_dark_INDICATOR_CHECKED(style);
    }
    return style;
};

void add_style_checkbox_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_checkbox_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_checkbox_dark_INDICATOR_DEFAULT(), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_add_style(obj, get_style_checkbox_dark_INDICATOR_CHECKED(), LV_PART_INDICATOR | LV_STATE_CHECKED);
};

void remove_style_checkbox_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_checkbox_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_checkbox_dark_INDICATOR_DEFAULT(), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_remove_style(obj, get_style_checkbox_dark_INDICATOR_CHECKED(), LV_PART_INDICATOR | LV_STATE_CHECKED);
};

//
// Style: slider_dark
//

void init_style_slider_dark_MAIN_DEFAULT(lv_style_t *style) {
    lv_style_set_text_color(style, lv_color_hex(0x7b3fa0));
    lv_style_set_text_opa(style, 255);
    lv_style_set_bg_color(style, lv_color_hex(0x7b3fa0));
    lv_style_set_bg_opa(style, 51);
    lv_style_set_border_color(style, lv_color_hex(0x000000));
    lv_style_set_bg_grad_color(style, lv_color_hex(0xc86cd8));
    lv_style_set_bg_grad_stop(style, 255);
};

lv_style_t *get_style_slider_dark_MAIN_DEFAULT() {
    static lv_style_t *style;
    if (!style) {
        style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
        lv_style_init(style);
        init_style_slider_dark_MAIN_DEFAULT(style);
    }
    return style;
};

void add_style_slider_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_add_style(obj, get_style_slider_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

void remove_style_slider_dark(lv_obj_t *obj) {
    (void)obj;
    lv_obj_remove_style(obj, get_style_slider_dark_MAIN_DEFAULT(), LV_PART_MAIN | LV_STATE_DEFAULT);
};

//
//
//

void add_style(lv_obj_t *obj, int32_t styleIndex) {
    typedef void (*AddStyleFunc)(lv_obj_t *obj);
    static const AddStyleFunc add_style_funcs[] = {
        add_style_screen_dark,
        add_style_top_bar,
        add_style_card_panel,
        add_style_scene_tile,
        add_style_nav_button,
        add_style_tabview_dark,
        add_style_tab_dark,
        add_style_switch_dark,
        add_style_keyboard_dark,
        add_style_spinner_dark,
        add_style_checkbox_dark,
        add_style_slider_dark,
    };
    add_style_funcs[styleIndex](obj);
}

void remove_style(lv_obj_t *obj, int32_t styleIndex) {
    typedef void (*RemoveStyleFunc)(lv_obj_t *obj);
    static const RemoveStyleFunc remove_style_funcs[] = {
        remove_style_screen_dark,
        remove_style_top_bar,
        remove_style_card_panel,
        remove_style_scene_tile,
        remove_style_nav_button,
        remove_style_tabview_dark,
        remove_style_tab_dark,
        remove_style_switch_dark,
        remove_style_keyboard_dark,
        remove_style_spinner_dark,
        remove_style_checkbox_dark,
        remove_style_slider_dark,
    };
    remove_style_funcs[styleIndex](obj);
}