// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

// Implementations of EEZ Studio "Actions" (declared in actions.h).
// This file lives OUTSIDE main/ui_*/ so EEZ Studio's Build never overwrites it.
// Add one function here for every new Action you create in EEZ Studio.

#include "actions.h"
#include "ui.h"
#include "screens.h"
#include "wifi_manager.h"
#include "artnet.h"
#include "scene_manager.h"
#include "ui_custom.h"

#include <stdio.h>

static lv_obj_t *find_settings_keyboard(void)
{
    if (!objects.settings) {
        return NULL;
    }

    uint32_t count = lv_obj_get_child_count(objects.settings);
    for (uint32_t i = 0; i < count; i++) {
        lv_obj_t *child = lv_obj_get_child(objects.settings, (int32_t)i);
        if (child && lv_obj_check_type(child, &lv_keyboard_class)) {
            return child;
        }
    }
    return NULL;
}

void action_show_home(lv_event_t *e) {
    (void)e;
    loadScreen(SCREEN_ID_MAIN);
}

void action_show_setup(lv_event_t *e) {
    (void)e;
    loadScreen(SCREEN_ID_SETTINGS);
}

static void show_keyboard_for(lv_obj_t *ta, lv_keyboard_mode_t mode, lv_obj_t *tab_page)
{
    lv_obj_t *kb = find_settings_keyboard();
    if (!kb || !ta) {
        return;
    }

    lv_keyboard_set_mode(kb, mode);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_remove_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kb);

    if (tab_page) {
        lv_obj_set_style_pad_bottom(tab_page, 210, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_scroll_to_view_recursive(ta, LV_ANIM_ON);
    }
}

static void hide_keyboard_for(lv_obj_t *ta, lv_obj_t *tab_page)
{
    lv_obj_t *kb = find_settings_keyboard();
    if (kb) {
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
        lv_keyboard_set_textarea(kb, NULL);
    }

    if (ta) {
        // Clear focus so tapping the field again re-triggers LV_EVENT_FOCUSED
        lv_obj_remove_state(ta, LV_STATE_FOCUSED);
    }

    if (tab_page) {
        lv_obj_set_style_pad_bottom(tab_page, 16, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_scroll_to_y(tab_page, 0, LV_ANIM_ON);
    }
}

void action_setup_wifi_password_text_keyboard_show(lv_event_t *e) {
    (void)e;
    show_keyboard_for(objects.setup_wifi_passwd_text, LV_KEYBOARD_MODE_TEXT_LOWER, objects.wifi_tab);
}

void action_setup_wifi_password_text_keyboard_hide(lv_event_t *e) {
    (void)e;
    hide_keyboard_for(objects.setup_wifi_passwd_text, objects.wifi_tab);
}

void action_setup_general_dot2_ip_text_keyboard_show(lv_event_t *e) {
    (void)e;
}

void action_setup_general_dot2_ip_text_keyboard_hide(lv_event_t *e) {
    (void)e;
}

void action_setup_general_dot2_ip_btn_pressed(lv_event_t *e) {
    (void)e;
}

void action_setup_wifi_trigger_scan(lv_event_t *e) {
    // If triggered by SetupTabView VALUE_CHANGED, only scan when the Wifi tab (index 1) is active
    if (e && lv_event_get_target_obj(e) == objects.setup_tab_view) {
        if (lv_tabview_get_tab_active(objects.setup_tab_view) != 1) {
            return;
        }
    }

    wifi_manager_trigger_scan();
}

void action_setup_wifi_password_hide_check_changed(lv_event_t *e) {
    if (!e || !objects.setup_wifi_passwd_text) {
        return;
    }

    lv_obj_t *cb = lv_event_get_target_obj(e);
    if (!cb) {
        return;
    }

    bool hide_password = lv_obj_has_state(cb, LV_STATE_CHECKED);
    lv_textarea_set_password_mode(objects.setup_wifi_passwd_text, hide_password);
}

void action_setup_wifi_password_changed(lv_event_t *e) {
    (void)e;
    if (!objects.setup_wifi_connect_btn || !objects.setup_wifi_passwd_text) {
        return;
    }

    const char *pwd = lv_textarea_get_text(objects.setup_wifi_passwd_text);
    bool has_text = (pwd && pwd[0] != '\0');

    if (has_text) {
        lv_obj_remove_state(objects.setup_wifi_connect_btn, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(objects.setup_wifi_connect_btn, LV_STATE_DISABLED);
    }
}

static int find_scene_slot_from_event(lv_event_t *e)
{
    if (!e) {
        return -1;
    }
    lv_obj_t *target = lv_event_get_target_obj(e);
    lv_obj_t *const btns[STORAGE_MAX_SCENES] = {
        objects.obj1__scene_button,  objects.obj2__scene_button,  objects.obj3__scene_button,  objects.obj4__scene_button,
        objects.obj5__scene_button,  objects.obj6__scene_button,  objects.obj7__scene_button,  objects.obj8__scene_button,
        objects.obj9__scene_button,  objects.obj10__scene_button, objects.obj11__scene_button, objects.obj12__scene_button,
        objects.obj13__scene_button, objects.obj14__scene_button, objects.obj15__scene_button, objects.obj16__scene_button,
    };
    for (int i = 0; i < STORAGE_MAX_SCENES; i++) {
        if (btns[i] && btns[i] == target) {
            return i;
        }
    }
    return -1;
}

void action_scene_button_short_clicked(lv_event_t *e) {
    int slot = find_scene_slot_from_event(e);
    if (slot < 0) {
        return;
    }
    scene_manager_recall((uint8_t)slot);
    ui_custom_update_scene_buttons();
}

void action_scene_button_long_pressed(lv_event_t *e) {
    int slot = find_scene_slot_from_event(e);
    if (slot < 0) {
        return;
    }
    ui_custom_open_scene_store_modal((uint8_t)slot);
}

void action_blackout_clicked(lv_event_t *e) {
    if (!e) {
        return;
    }
    lv_obj_t *btn = lv_event_get_target_obj(e);
    bool blackout = btn ? lv_obj_has_state(btn, LV_STATE_CHECKED) : false;

    lv_obj_t *const bo_btns[2] = { objects.obj0__black_btn, objects.obj17__black_btn };
    for (int i = 0; i < 2; i++) {
        if (bo_btns[i] && bo_btns[i] != btn) {
            if (blackout) {
                lv_obj_add_state(bo_btns[i], LV_STATE_CHECKED);
            } else {
                lv_obj_remove_state(bo_btns[i], LV_STATE_CHECKED);
            }
        }
    }

    scene_manager_set_blackout(blackout);
}

void action_status_btn_clicked(lv_event_t *e) {
    (void)e;
    scene_manager_toggle_source_mode();
    ui_custom_update_scene_buttons();
}

void action_scene_store_name_keyboard_show(lv_event_t *e) {
    (void)e;
    ui_custom_show_main_keyboard(true);
}

void action_scene_store_name_keyboard_hide(lv_event_t *e) {
    (void)e;
    ui_custom_show_main_keyboard(false);
    if (objects.scene_store_name_text) {
        lv_obj_remove_state(objects.scene_store_name_text, LV_STATE_FOCUSED);
    }
}

void action_scene_store_delete_btn(lv_event_t *e) {
    (void)e;
    ui_custom_delete_staged_scene();
}

void action_setup_general_fade_time_changed(lv_event_t *e) {
    (void)e;
    if (!objects.setup_general_fade_time_slider) {
        return;
    }

    int32_t raw = lv_slider_get_value(objects.setup_general_fade_time_slider);
    if (raw < 0) {
        raw = 0;
    } else if (raw > 5000) {
        raw = 5000;
    }

    /* Snap to 100 ms steps for clean display and touch selection */
    uint16_t snapped = (uint16_t)(((raw + 50) / 100) * 100);
    lv_slider_set_value(objects.setup_general_fade_time_slider, (int32_t)snapped, LV_ANIM_OFF);

    if (objects.setup_general_fade_time_value_label) {
        lv_label_set_text_fmt(objects.setup_general_fade_time_value_label, "Fade: %u ms", (unsigned)snapped);
    }

    storage_set_fade_time_async(snapped);
}

void action_setup_general_blackout_fade_time_changed(lv_event_t *e) {
    (void)e;
    if (!objects.setup_general_blackout_fade_time_slider) {
        return;
    }

    int32_t raw = lv_slider_get_value(objects.setup_general_blackout_fade_time_slider);
    if (raw < 0) {
        raw = 0;
    } else if (raw > 5000) {
        raw = 5000;
    }

    /* Snap to 100 ms steps for clean display and touch selection */
    uint16_t snapped = (uint16_t)(((raw + 50) / 100) * 100);
    lv_slider_set_value(objects.setup_general_blackout_fade_time_slider, (int32_t)snapped, LV_ANIM_OFF);

    if (objects.setup_general_blackout_fade_time_value_label) {
        lv_label_set_text_fmt(objects.setup_general_blackout_fade_time_value_label, "BO Fade: %u ms", (unsigned)snapped);
    }

    storage_set_blackout_fade_time_async(snapped);
}