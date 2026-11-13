#ifndef EEZ_LVGL_UI_SCREENS_H
#define EEZ_LVGL_UI_SCREENS_H

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

// Screens

enum ScreensEnum {
    _SCREEN_ID_FIRST = 1,
    SCREEN_ID_MAIN = 1,
    SCREEN_ID_SETTINGS = 2,
    _SCREEN_ID_LAST = 2
};

typedef struct _objects_t {
    lv_obj_t *main;
    lv_obj_t *settings;
    lv_obj_t *obj0;
    lv_obj_t *obj0__home_btn;
    lv_obj_t *obj0__setup_btn;
    lv_obj_t *obj0__artnet_status_led;
    lv_obj_t *obj0__artnet_status_label;
    lv_obj_t *obj1;
    lv_obj_t *obj1__obj0;
    lv_obj_t *obj2;
    lv_obj_t *obj2__obj0;
    lv_obj_t *obj3;
    lv_obj_t *obj3__obj0;
    lv_obj_t *obj4;
    lv_obj_t *obj4__obj0;
    lv_obj_t *obj5;
    lv_obj_t *obj5__obj0;
    lv_obj_t *obj6;
    lv_obj_t *obj6__obj0;
    lv_obj_t *obj7;
    lv_obj_t *obj7__obj0;
    lv_obj_t *obj8;
    lv_obj_t *obj8__obj0;
    lv_obj_t *obj9;
    lv_obj_t *obj9__obj0;
    lv_obj_t *obj10;
    lv_obj_t *obj10__obj0;
    lv_obj_t *obj11;
    lv_obj_t *obj11__obj0;
    lv_obj_t *obj12;
    lv_obj_t *obj12__obj0;
    lv_obj_t *obj13;
    lv_obj_t *obj13__home_btn;
    lv_obj_t *obj13__setup_btn;
    lv_obj_t *obj13__artnet_status_led;
    lv_obj_t *obj13__artnet_status_label;
    lv_obj_t *setup_tab_view;
    lv_obj_t *general_tab;
    lv_obj_t *setup_general_dot2_ip;
    lv_obj_t *setup_general_dot2_ip_btn;
    lv_obj_t *wifi_tab;
    lv_obj_t *setup_wifi_ssid_container;
    lv_obj_t *setup_wifi_ssid_drop_down;
    lv_obj_t *re_scan_btn;
    lv_obj_t *setup_wifi_password_container;
    lv_obj_t *setup_wifi_passwd_text;
    lv_obj_t *setup_wifi_connect_container;
    lv_obj_t *setup_wifi_connect_btn;
    lv_obj_t *debug_tab;
    lv_obj_t *diagnose_tab;
    lv_obj_t *setup_diag_own_ip;
    lv_obj_t *setup_diag_gateway_ip;
    lv_obj_t *setup_diag_artnet_source_addr_lbl;
    lv_obj_t *setup_diag_artnet_fps;
    lv_obj_t *setup_wifi_scanning_spinner_container;
} objects_t;

extern objects_t objects;

void create_screen_main();
void tick_screen_main();

void create_screen_settings();
void tick_screen_settings();

void create_user_widget_top(lv_obj_t *parent_obj, int startWidgetIndex);
void tick_user_widget_top(int startWidgetIndex);

void create_user_widget_scene_button(lv_obj_t *parent_obj, int startWidgetIndex);
void tick_user_widget_scene_button(int startWidgetIndex);

void tick_screen_by_id(enum ScreensEnum screenId);
void tick_screen(int screen_index);

void create_screens();

#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_SCREENS_H*/