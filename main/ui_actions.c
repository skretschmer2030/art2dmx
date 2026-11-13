// Implementations of EEZ Studio "Actions" (declared in ui/actions.h).
// This file lives OUTSIDE main/ui/ so EEZ Studio's Build never overwrites it.
// Add one function here for every new Action you create in EEZ Studio.

#include "ui/actions.h"
#include "ui/ui.h"
#include "ui/screens.h"
#include "wifi_manager.h"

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

void action_setup_wifi_password_text_keyboard_show(lv_event_t *e) {
    (void)e;
    lv_obj_t *kb = find_settings_keyboard();
    if (!kb || !objects.setup_wifi_passwd_text) {
        return;
    }

    lv_keyboard_set_textarea(kb, objects.setup_wifi_passwd_text);
    lv_obj_remove_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kb);

    if (objects.wifi) {
        // Add bottom padding so the Wifi tab can scroll the password field above the keyboard
        lv_obj_set_style_pad_bottom(objects.wifi, 210, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_scroll_to_view_recursive(objects.setup_wifi_passwd_text, LV_ANIM_ON);
    }
}

void action_setup_wifi_password_text_keyboard_hide(lv_event_t *e) {
    (void)e;
    lv_obj_t *kb = find_settings_keyboard();
    if (kb) {
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
        lv_keyboard_set_textarea(kb, NULL);
    }

    if (objects.setup_wifi_passwd_text) {
        // Clear focus so tapping the password field again re-triggers LV_EVENT_FOCUSED
        lv_obj_remove_state(objects.setup_wifi_passwd_text, LV_STATE_FOCUSED);
    }

    if (objects.wifi) {
        lv_obj_set_style_pad_bottom(objects.wifi, 16, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_scroll_to_y(objects.wifi, 0, LV_ANIM_ON);
    }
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
