#ifndef EEZ_LVGL_UI_EVENTS_H
#define EEZ_LVGL_UI_EVENTS_H

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

extern void action_show_setup(lv_event_t * e);
extern void action_show_home(lv_event_t * e);
extern void action_setup_wifi_password_text_keyboard_show(lv_event_t * e);
extern void action_setup_wifi_password_text_keyboard_hide(lv_event_t * e);
extern void action_setup_wifi_trigger_scan(lv_event_t * e);
extern void action_setup_wifi_password_hide_check_changed(lv_event_t * e);
extern void action_setup_wifi_password_changed(lv_event_t * e);
extern void action_setup_general_dot2_ip_text_keyboard_show(lv_event_t * e);
extern void action_setup_general_dot2_ip_text_keyboard_hide(lv_event_t * e);
extern void action_setup_general_dot2_ip_btn_pressed(lv_event_t * e);
extern void action_scene_button_short_clicked(lv_event_t * e);
extern void action_scene_button_long_pressed(lv_event_t * e);
extern void action_blackout_clicked(lv_event_t * e);
extern void action_scene_store_name_keyboard_show(lv_event_t * e);
extern void action_scene_store_name_keyboard_hide(lv_event_t * e);
extern void action_status_btn_clicked(lv_event_t * e);
extern void action_scene_store_delete_btn(lv_event_t * e);
extern void action_setup_general_fade_time_changed(lv_event_t * e);
extern void action_setup_general_blackout_fade_time_changed(lv_event_t * e);

#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_EVENTS_H*/