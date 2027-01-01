// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "ui_custom.h"
#include "actions.h"
#include "screens.h"
#include "display.h"
#include "storage_service.h"
#include "wifi_manager.h"
#include "artnet.h"
#include "scene_manager.h"
#include "status_indicator.h"

#include <stdio.h>
#include <string.h>

static void style_setup_tabview(lv_obj_t *tabview)
{
    if (!tabview) {
        return;
    }

    // Clip tab bar to the rounded card corners of SetupTabView
    lv_obj_set_style_clip_corner(tabview, true, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *tab_bar = lv_tabview_get_tab_bar(tabview);
    if (!tab_bar) {
        return;
    }

    // Match dark theme instead of default LVGL white/grey tab bar
    lv_obj_set_style_bg_color(tab_bar, lv_color_hex(0x282a3d), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(tab_bar, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(tab_bar, lv_color_hex(0x454a66), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(tab_bar, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_side(tab_bar, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN | LV_STATE_DEFAULT);

    uint32_t tab_count = lv_obj_get_child_count(tab_bar);
    for (uint32_t i = 0; i < tab_count; i++) {
        lv_obj_t *btn = lv_obj_get_child(tab_bar, (int32_t)i);
        if (!btn) {
            continue;
        }

        // Inactive tab button
        lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_color(btn, lv_color_hex(0xb0b4cc), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);

        // Active (checked) tab button: purple tint + pink accent underline
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x8b63da), LV_PART_MAIN | LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(btn, 70, LV_PART_MAIN | LV_STATE_CHECKED);
        lv_obj_set_style_text_color(btn, lv_color_hex(0xffffff), LV_PART_MAIN | LV_STATE_CHECKED);
        lv_obj_set_style_border_color(btn, lv_color_hex(0xec4887), LV_PART_MAIN | LV_STATE_CHECKED);
        lv_obj_set_style_border_width(btn, 3, LV_PART_MAIN | LV_STATE_CHECKED);
        lv_obj_set_style_border_side(btn, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN | LV_STATE_CHECKED);

        // Pressed feedback
        lv_obj_set_style_bg_color(btn, lv_color_hex(0xec4887), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(btn, 120, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_text_color(btn, lv_color_hex(0xffffff), LV_PART_MAIN | LV_STATE_PRESSED);
    }
}

static void style_dropdown_list(lv_obj_t *dd)
{
    lv_obj_t *list = lv_dropdown_get_list(dd);
    if (!list) {
        return;
    }

    lv_obj_set_style_bg_color(list, lv_color_hex(0x2e3146), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(list, lv_color_hex(0x454a66), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(list, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(list, lv_color_hex(0xffffff), LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_set_style_bg_color(list, lv_color_hex(0x8b63da), LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(list, lv_color_hex(0xffffff), LV_PART_SELECTED | LV_STATE_CHECKED);

    lv_obj_set_style_bg_color(list, lv_color_hex(0xec4887), LV_PART_SELECTED | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_SELECTED | LV_STATE_PRESSED);
}

static void dropdown_ready_cb(lv_event_t *e)
{
    style_dropdown_list(lv_event_get_target_obj(e));
}

static void style_dropdown(lv_obj_t *dd)
{
    if (!dd) {
        return;
    }

    style_dropdown_list(dd);
    lv_obj_add_event_cb(dd, dropdown_ready_cb, LV_EVENT_READY, NULL);
}

static wifi_mgr_ap_info_t s_ui_aps[WIFI_MGR_MAX_SCAN_APS];
static uint16_t           s_ui_ap_count = 0;

static void update_connect_btn_state(void)
{
    action_setup_wifi_password_changed(NULL);
}

static void sync_password_field_for_selected_ssid(const device_config_t *cfg)
{
    if (!objects.setup_wifi_passwd_text || !objects.setup_wifi_ssid_drop_down) {
        return;
    }

    // Never overwrite what the user is currently typing
    if (lv_obj_has_state(objects.setup_wifi_passwd_text, LV_STATE_FOCUSED)) {
        return;
    }

    uint32_t idx = lv_dropdown_get_selected(objects.setup_wifi_ssid_drop_down);
    if (idx < s_ui_ap_count && cfg && cfg->wifi_ssid[0] != '\0' &&
        strcmp(s_ui_aps[idx].ssid, cfg->wifi_ssid) == 0) {
        lv_textarea_set_text(objects.setup_wifi_passwd_text, cfg->wifi_password);
    } else {
        lv_textarea_set_text(objects.setup_wifi_passwd_text, "");
    }
    update_connect_btn_state();
}

static void init_ssid_dropdown_placeholder(const device_config_t *cfg)
{
    if (!objects.setup_wifi_ssid_drop_down) {
        return;
    }

    char connected_ssid[33] = { 0 };
    bool is_conn = (wifi_manager_get_connected_ssid(connected_ssid, sizeof(connected_ssid)) == ESP_OK);

    if (is_conn) {
        memset(&s_ui_aps[0], 0, sizeof(s_ui_aps[0]));
        strlcpy(s_ui_aps[0].ssid, connected_ssid, sizeof(s_ui_aps[0].ssid));
        s_ui_aps[0].is_connected = true;
        s_ui_ap_count = 1;

        char buf[38];
        snprintf(buf, sizeof(buf), "* %s", connected_ssid);
        lv_dropdown_set_options(objects.setup_wifi_ssid_drop_down, buf);
        lv_dropdown_set_selected(objects.setup_wifi_ssid_drop_down, 0);
    } else if (cfg && cfg->wifi_ssid[0] != '\0') {
        memset(&s_ui_aps[0], 0, sizeof(s_ui_aps[0]));
        strlcpy(s_ui_aps[0].ssid, cfg->wifi_ssid, sizeof(s_ui_aps[0].ssid));
        s_ui_ap_count = 1;

        lv_dropdown_set_options(objects.setup_wifi_ssid_drop_down, cfg->wifi_ssid);
        lv_dropdown_set_selected(objects.setup_wifi_ssid_drop_down, 0);
    } else {
        s_ui_ap_count = 0;
        lv_dropdown_set_options(objects.setup_wifi_ssid_drop_down, "(Tap Re-Scan)");
    }

    sync_password_field_for_selected_ssid(cfg);
}

static void update_ssid_dropdown(void)
{
    if (!objects.setup_wifi_ssid_drop_down) {
        return;
    }

    if (wifi_manager_get_scan_results(s_ui_aps, WIFI_MGR_MAX_SCAN_APS, &s_ui_ap_count) != ESP_OK ||
        s_ui_ap_count == 0) {
        lv_dropdown_set_options(objects.setup_wifi_ssid_drop_down, "(No networks found)");
        return;
    }

    device_config_t cfg;
    storage_get_device_config(&cfg);

    // Build newline-separated options string (prefix connected SSID with "* ")
    static char options_buf[WIFI_MGR_MAX_SCAN_APS * 38];
    size_t pos = 0;
    uint16_t selected_idx = 0;
    bool found_connected = false;

    for (uint16_t i = 0; i < s_ui_ap_count; i++) {
        if (i > 0 && pos + 1 < sizeof(options_buf)) {
            options_buf[pos++] = '\n';
        }
        int written = snprintf(options_buf + pos, sizeof(options_buf) - pos, "%s%s",
                               s_ui_aps[i].is_connected ? "* " : "",
                               s_ui_aps[i].ssid);
        if (written > 0) {
            size_t avail = sizeof(options_buf) - pos - 1;
            pos += ((size_t)written < avail) ? (size_t)written : avail;
        }
        if (s_ui_aps[i].is_connected) {
            selected_idx = i;
            found_connected = true;
        } else if (!found_connected && cfg.wifi_ssid[0] != '\0' &&
                   strcmp(s_ui_aps[i].ssid, cfg.wifi_ssid) == 0) {
            selected_idx = i;
        }
    }
    options_buf[pos] = '\0';

    lv_dropdown_set_options(objects.setup_wifi_ssid_drop_down, options_buf);
    lv_dropdown_set_selected(objects.setup_wifi_ssid_drop_down, selected_idx);
    sync_password_field_for_selected_ssid(&cfg);
}

static lv_obj_t *s_wifi_enable_switch = NULL;

static lv_obj_t *find_wifi_enable_switch(void)
{
    if (!objects.wifi_tab) {
        return NULL;
    }
    uint32_t row_count = lv_obj_get_child_count(objects.wifi_tab);
    for (uint32_t r = 0; r < row_count; r++) {
        lv_obj_t *row = lv_obj_get_child(objects.wifi_tab, (int32_t)r);
        if (!row) {
            continue;
        }
        uint32_t child_count = lv_obj_get_child_count(row);
        for (uint32_t c = 0; c < child_count; c++) {
            lv_obj_t *child = lv_obj_get_child(row, (int32_t)c);
            if (child && lv_obj_check_type(child, &lv_switch_class)) {
                return child;
            }
        }
    }
    return NULL;
}

static void set_wifi_rows_visible(bool visible)
{
    lv_obj_t *containers[] = {
        objects.setup_wifi_ssid_container,
        objects.setup_wifi_password_container,
        objects.setup_wifi_connect_container,
    };
    for (size_t i = 0; i < sizeof(containers) / sizeof(containers[0]); i++) {
        if (!containers[i]) {
            continue;
        }
        if (visible) {
            lv_obj_remove_flag(containers[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(containers[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (!visible) {
        if (objects.setup_wifi_scanning_spinner_container) {
            lv_obj_add_flag(objects.setup_wifi_scanning_spinner_container, LV_OBJ_FLAG_HIDDEN);
        }
        action_setup_wifi_password_text_keyboard_hide(NULL);
    }
}

static void update_diag_ip_labels(void)
{
    wifi_mgr_ip_info_t info;
    bool connected = (wifi_manager_get_ip_info(&info) == ESP_OK);

    if (objects.setup_diag_own_ip) {
        if (connected) {
            lv_label_set_text_fmt(objects.setup_diag_own_ip, IPSTR, IP2STR(&info.ip));
        } else {
            lv_label_set_text(objects.setup_diag_own_ip, "-");
        }
    }

    if (objects.setup_diag_gateway_ip) {
        if (connected) {
            lv_label_set_text_fmt(objects.setup_diag_gateway_ip, IPSTR, IP2STR(&info.gw));
        } else {
            lv_label_set_text(objects.setup_diag_gateway_ip, "-");
        }
    }

    if (objects.setup_general_qr) {
        if (connected) {
            char url[32];
            int len = snprintf(url, sizeof(url), "http://" IPSTR "/", IP2STR(&info.ip));
            if (len > 0) {
                lv_qrcode_update(objects.setup_general_qr, url, (uint32_t)len);
            }
            lv_obj_remove_flag(objects.setup_general_qr, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(objects.setup_general_qr, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void wifi_enable_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    if (!sw) {
        return;
    }

    bool enabled = lv_obj_has_state(sw, LV_STATE_CHECKED);
    set_wifi_rows_visible(enabled);

    if (enabled) {
        wifi_manager_enable();
        wifi_manager_trigger_scan();
    } else {
        wifi_manager_disable();
    }
}

static void wifi_mgr_ui_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;

    if (!display_lvgl_lock(UINT32_MAX)) {
        return;
    }

    switch (id) {
        case WIFI_MGR_EVENT_ENABLED:
            if (s_wifi_enable_switch) {
                lv_obj_add_state(s_wifi_enable_switch, LV_STATE_CHECKED);
            }
            set_wifi_rows_visible(true);
            break;

        case WIFI_MGR_EVENT_DISABLED:
            if (s_wifi_enable_switch) {
                lv_obj_remove_state(s_wifi_enable_switch, LV_STATE_CHECKED);
            }
            set_wifi_rows_visible(false);
            update_diag_ip_labels();
            break;

        case WIFI_MGR_EVENT_SCAN_STARTED:
            if (objects.setup_wifi_scanning_spinner_container) {
                lv_obj_remove_flag(objects.setup_wifi_scanning_spinner_container, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(objects.setup_wifi_scanning_spinner_container);
            }
            break;

        case WIFI_MGR_EVENT_SCAN_DONE:
            update_ssid_dropdown();
            if (objects.setup_wifi_scanning_spinner_container) {
                lv_obj_add_flag(objects.setup_wifi_scanning_spinner_container, LV_OBJ_FLAG_HIDDEN);
            }
            break;

        case WIFI_MGR_EVENT_CONNECTED:
            update_diag_ip_labels();
            if (objects.setup_wifi_passwd_text &&
                lv_obj_has_state(objects.setup_wifi_passwd_text, LV_STATE_FOCUSED)) {
                break;
            }
            if (s_ui_ap_count <= 1) {
                device_config_t cfg;
                storage_get_device_config(&cfg);
                init_ssid_dropdown_placeholder(&cfg);
                // Populate full AP list in background without interrupting connection
                wifi_manager_trigger_scan();
            } else {
                update_ssid_dropdown();
            }
            break;

        case WIFI_MGR_EVENT_DISCONNECTED:
            update_diag_ip_labels();
            if (objects.setup_wifi_passwd_text &&
                lv_obj_has_state(objects.setup_wifi_passwd_text, LV_STATE_FOCUSED)) {
                break;
            }
            if (s_ui_ap_count > 0) {
                update_ssid_dropdown();
            }
            break;

        default:
            break;
    }

    display_lvgl_unlock();
}

static void wifi_ssid_dropdown_cb(lv_event_t *e)
{
    (void)e;
    device_config_t cfg;
    storage_get_device_config(&cfg);
    sync_password_field_for_selected_ssid(&cfg);
}

static void wifi_connect_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!objects.setup_wifi_ssid_drop_down || s_ui_ap_count == 0) {
        return;
    }

    uint32_t idx = lv_dropdown_get_selected(objects.setup_wifi_ssid_drop_down);
    if (idx >= s_ui_ap_count) {
        return;
    }

    const char *password = objects.setup_wifi_passwd_text
                               ? lv_textarea_get_text(objects.setup_wifi_passwd_text)
                               : "";
    wifi_manager_connect(s_ui_aps[idx].ssid, password, true);
}

static void update_diag_artnet_labels(void)
{
    artnet_status_t st;
    artnet_get_status(&st);

    if (objects.setup_diag_artnet_fps) {
        if (st.online) {
            lv_label_set_text_fmt(objects.setup_diag_artnet_fps, "%lu", (unsigned long)st.fps);
        } else {
            lv_label_set_text(objects.setup_diag_artnet_fps, "-");
        }
    }

    if (objects.setup_diag_artnet_source_addr_lbl) {
        if (st.online) {
            lv_label_set_text_fmt(objects.setup_diag_artnet_source_addr_lbl, IPSTR, IP2STR(&st.source_ip));
        } else {
            lv_label_set_text(objects.setup_diag_artnet_source_addr_lbl, "-");
        }
    }
}

static void diag_refresh_timer_cb(lv_timer_t *t)
{
    (void)t;
    update_diag_artnet_labels();
}

static uint8_t s_store_slot = 0;
static uint32_t s_store_color_hex = 0xFFB300;

static lv_obj_t *get_color_swatch_btn(size_t idx)
{
    lv_obj_t *const btns[12] = {
        objects.scene_store_color_btn1,  objects.scene_store_color_btn2,
        objects.scene_store_color_btn3,  objects.scene_store_color_btn4,
        objects.scene_store_color_btn5,  objects.scene_store_color_btn6,
        objects.scene_store_color_btn7,  objects.scene_store_color_btn8,
        objects.scene_store_color_btn9,  objects.scene_store_color_btn10,
        objects.scene_store_color_btn11, objects.scene_store_color_btn12,
    };
    return (idx < 12) ? btns[idx] : NULL;
}

static uint32_t get_color_swatch_hex(size_t idx)
{
    lv_obj_t *btn = get_color_swatch_btn(idx);
    if (!btn) {
        return 0xFFB300U;
    }
    lv_color_t col = lv_obj_get_style_bg_color(btn, LV_PART_MAIN | LV_STATE_DEFAULT);
    return lv_color_to_u32(col) & 0x00FFFFFFU;
}

static void update_color_swatch_selection(void)
{
    for (size_t i = 0; i < 12; i++) {
        lv_obj_t *btn = get_color_swatch_btn(i);
        if (!btn) {
            continue;
        }
        bool selected = (get_color_swatch_hex(i) == s_store_color_hex);
        if (selected) {
            lv_obj_set_style_border_width(btn, 3, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_color(btn, lv_color_hex(0xFFFFFF), LV_PART_MAIN | LV_STATE_DEFAULT);
        } else {
            lv_obj_set_style_border_width(btn, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_color(btn, lv_color_hex(0x454A66), LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }
}

static void scene_store_color_btn_cb(lv_event_t *e)
{
    if (!e) {
        return;
    }
    lv_obj_t *target = lv_event_get_target_obj(e);
    for (size_t i = 0; i < 12; i++) {
        if (get_color_swatch_btn(i) == target) {
            s_store_color_hex = get_color_swatch_hex(i);
            update_color_swatch_selection();
            break;
        }
    }
}

static lv_obj_t *get_scene_button(uint8_t slot)
{
    lv_obj_t *const btns[STORAGE_MAX_SCENES] = {
        objects.obj1__scene_button,  objects.obj2__scene_button,  objects.obj3__scene_button,  objects.obj4__scene_button,
        objects.obj5__scene_button,  objects.obj6__scene_button,  objects.obj7__scene_button,  objects.obj8__scene_button,
        objects.obj9__scene_button,  objects.obj10__scene_button, objects.obj11__scene_button, objects.obj12__scene_button,
        objects.obj13__scene_button, objects.obj14__scene_button, objects.obj15__scene_button, objects.obj16__scene_button,
    };
    return (slot < STORAGE_MAX_SCENES) ? btns[slot] : NULL;
}

static lv_obj_t *get_scene_label(uint8_t slot)
{
    lv_obj_t *const lbls[STORAGE_MAX_SCENES] = {
        objects.obj1__scene_name_lbl,  objects.obj2__scene_name_lbl,  objects.obj3__scene_name_lbl,  objects.obj4__scene_name_lbl,
        objects.obj5__scene_name_lbl,  objects.obj6__scene_name_lbl,  objects.obj7__scene_name_lbl,  objects.obj8__scene_name_lbl,
        objects.obj9__scene_name_lbl,  objects.obj10__scene_name_lbl, objects.obj11__scene_name_lbl, objects.obj12__scene_name_lbl,
        objects.obj13__scene_name_lbl, objects.obj14__scene_name_lbl, objects.obj15__scene_name_lbl, objects.obj16__scene_name_lbl,
    };
    return (slot < STORAGE_MAX_SCENES) ? lbls[slot] : NULL;
}

static void apply_scene_tile_style(lv_obj_t *btn, bool is_empty, bool is_active, uint32_t color_hex)
{
    lv_color_t top_col;
    lv_color_t bot_col;
    lv_color_t border_col;
    lv_color_t shadow_col;
    int32_t border_w;

    if (is_empty) {
        top_col    = lv_color_hex(0x33374d);
        bot_col    = lv_color_hex(0x26293b);
        border_col = lv_color_hex(0x334155);
        shadow_col = lv_color_hex(0x141520);
        border_w   = 1;
    } else {
        lv_color_t scene_col = lv_color_hex(color_hex);
        if (is_active) {
            top_col    = lv_color_mix(scene_col, lv_color_hex(0x33374d), 165);
            bot_col    = lv_color_mix(scene_col, lv_color_hex(0x202333), 75);
            border_col = lv_color_mix(lv_color_white(), scene_col, 115);
            shadow_col = scene_col;
            border_w   = 3;
        } else {
            top_col    = lv_color_mix(scene_col, lv_color_hex(0x33374d), 95);
            bot_col    = lv_color_mix(scene_col, lv_color_hex(0x202333), 25);
            border_col = lv_color_mix(scene_col, lv_color_hex(0x454a66), 110);
            shadow_col = lv_color_hex(0x141520);
            border_w   = 1;
        }
    }

    static const lv_style_selector_t selectors[] = {
        LV_PART_MAIN | LV_STATE_DEFAULT,
        LV_PART_MAIN | LV_STATE_CHECKED,
        LV_PART_MAIN | LV_STATE_PRESSED,
    };
    for (size_t s = 0; s < sizeof(selectors) / sizeof(selectors[0]); s++) {
        lv_obj_set_style_bg_color(btn, top_col, selectors[s]);
        lv_obj_set_style_bg_grad_color(btn, bot_col, selectors[s]);
        lv_obj_set_style_bg_grad_dir(btn, LV_GRAD_DIR_VER, selectors[s]);
        lv_obj_set_style_border_width(btn, border_w, selectors[s]);
        lv_obj_set_style_border_color(btn, border_col, selectors[s]);
        lv_obj_set_style_shadow_color(btn, shadow_col, selectors[s]);
    }
}

void ui_custom_update_scene_buttons(void)
{
    scene_manager_state_t st;
    scene_manager_get_state(&st);

    for (uint8_t i = 0; i < STORAGE_MAX_SCENES; i++) {
        lv_obj_t *btn = get_scene_button(i);
        lv_obj_t *lbl = get_scene_label(i);
        scene_meta_t meta;
        if (storage_get_scene_meta(i, &meta) != ESP_OK) {
            continue;
        }

        if (lbl) {
            if (meta.is_empty) {
                lv_label_set_text_fmt(lbl, "+ Slot %u", (unsigned)(i + 1));
            } else {
                lv_label_set_text(lbl, meta.name);
            }
        }

        if (btn) {
            bool is_active = (st.source_mode == SCENE_SOURCE_STANDALONE) &&
                             ((st.active_slots_mask & (1U << i)) != 0);
            if (is_active) {
                lv_obj_add_state(btn, LV_STATE_CHECKED);
            } else {
                lv_obj_remove_state(btn, LV_STATE_CHECKED);
            }
            apply_scene_tile_style(btn, meta.is_empty, is_active, meta.color_hex);
        }
    }
}

void ui_custom_show_main_keyboard(bool show)
{
    lv_obj_t *modal = objects.main_store_scene_popup_container;
    if (objects.main_keyboard) {
        if (show) {
            lv_keyboard_set_mode(objects.main_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
            lv_keyboard_set_textarea(objects.main_keyboard, objects.scene_store_name_text);
            lv_obj_remove_flag(objects.main_keyboard, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(objects.main_keyboard);
        } else {
            lv_obj_add_flag(objects.main_keyboard, LV_OBJ_FLAG_HIDDEN);
            lv_keyboard_set_textarea(objects.main_keyboard, NULL);
        }
    }
    if (modal) {
        if (show) {
            lv_obj_set_style_flex_main_place(modal, LV_FLEX_ALIGN_START, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_pad_top(modal, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
        } else {
            lv_obj_set_style_flex_main_place(modal, LV_FLEX_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_pad_top(modal, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }
}

void ui_custom_open_scene_store_modal(uint8_t slot)
{
    s_store_slot = slot;
    scene_manager_capture_staging();

    scene_meta_t meta;
    if (storage_get_scene_meta(slot, &meta) != ESP_OK) {
        return;
    }

    if (objects.scene_store_title_lbl) {
        lv_label_set_text_fmt(objects.scene_store_title_lbl, "Scene #%02u", (unsigned)(slot + 1));
    }
    if (objects.scene_store_name_text) {
        lv_textarea_set_text(objects.scene_store_name_text, meta.is_empty ? "" : meta.name);
        lv_obj_remove_state(objects.scene_store_name_text, LV_STATE_FOCUSED);
    }

    lv_obj_t *const checks[] = {
        objects.scene_store_all_check,
        objects.scene_store_mh_pos_check,
        objects.scene_store_mh_light_check,
        objects.scene_store_spots_check,
        objects.scene_store_front_check,
        objects.scene_store_back_check,
        objects.scene_store_effect_check,
    };
    for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); i++) {
        if (checks[i]) {
            lv_obj_remove_state(checks[i], LV_STATE_CHECKED);
        }
    }

    ui_custom_show_main_keyboard(false);

    s_store_color_hex = meta.is_empty ? get_color_swatch_hex(slot % 12) : meta.color_hex;
    update_color_swatch_selection();

    if (objects.main_store_scene_popup_container) {
        lv_obj_remove_flag(objects.main_store_scene_popup_container, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(objects.main_store_scene_popup_container);
    }
}

static void close_scene_store_modal(void)
{
    ui_custom_show_main_keyboard(false);
    if (objects.scene_store_name_text) {
        lv_obj_remove_state(objects.scene_store_name_text, LV_STATE_FOCUSED);
    }
    if (objects.main_store_scene_popup_container) {
        lv_obj_add_flag(objects.main_store_scene_popup_container, LV_OBJ_FLAG_HIDDEN);
    }
}

static void scene_store_all_check_cb(lv_event_t *e)
{
    (void)e;
    if (!objects.scene_store_all_check) {
        return;
    }
    bool all = lv_obj_has_state(objects.scene_store_all_check, LV_STATE_CHECKED);
    lv_obj_t *const groups[] = {
        objects.scene_store_mh_pos_check,
        objects.scene_store_mh_light_check,
        objects.scene_store_spots_check,
        objects.scene_store_front_check,
        objects.scene_store_back_check,
        objects.scene_store_effect_check,
    };
    for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++) {
        if (groups[i]) {
            if (all) {
                lv_obj_add_state(groups[i], LV_STATE_CHECKED);
            } else {
                lv_obj_remove_state(groups[i], LV_STATE_CHECKED);
            }
        }
    }
}

static void scene_store_group_check_cb(lv_event_t *e)
{
    (void)e;
    if (!objects.scene_store_all_check) {
        return;
    }
    lv_obj_t *const groups[] = {
        objects.scene_store_mh_pos_check,
        objects.scene_store_mh_light_check,
        objects.scene_store_spots_check,
        objects.scene_store_front_check,
        objects.scene_store_back_check,
        objects.scene_store_effect_check,
    };
    bool all_checked = true;
    for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++) {
        if (groups[i] && !lv_obj_has_state(groups[i], LV_STATE_CHECKED)) {
            all_checked = false;
            break;
        }
    }
    if (all_checked) {
        lv_obj_add_state(objects.scene_store_all_check, LV_STATE_CHECKED);
    } else {
        lv_obj_remove_state(objects.scene_store_all_check, LV_STATE_CHECKED);
    }
}

static void scene_store_cancel_cb(lv_event_t *e)
{
    (void)e;
    close_scene_store_modal();
}

void ui_custom_delete_staged_scene(void)
{
    scene_manager_delete_slot(s_store_slot);
    close_scene_store_modal();
    ui_custom_update_scene_buttons();
}

static void scene_store_save_cb(lv_event_t *e)
{
    (void)e;
    const char *name = objects.scene_store_name_text
                           ? lv_textarea_get_text(objects.scene_store_name_text)
                           : "";

    uint8_t group_bits = 0;
    if (objects.scene_store_all_check &&
        lv_obj_has_state(objects.scene_store_all_check, LV_STATE_CHECKED)) {
        group_bits = 0xFF;
    } else {
        if (objects.scene_store_mh_pos_check && lv_obj_has_state(objects.scene_store_mh_pos_check, LV_STATE_CHECKED)) {
            group_bits |= (1U << 0);
        }
        if (objects.scene_store_mh_light_check && lv_obj_has_state(objects.scene_store_mh_light_check, LV_STATE_CHECKED)) {
            group_bits |= (1U << 1);
        }
        if (objects.scene_store_spots_check && lv_obj_has_state(objects.scene_store_spots_check, LV_STATE_CHECKED)) {
            group_bits |= (1U << 2);
        }
        if (objects.scene_store_front_check && lv_obj_has_state(objects.scene_store_front_check, LV_STATE_CHECKED)) {
            group_bits |= (1U << 3);
        }
        if (objects.scene_store_back_check && lv_obj_has_state(objects.scene_store_back_check, LV_STATE_CHECKED)) {
            group_bits |= (1U << 4);
        }
        if (objects.scene_store_effect_check && lv_obj_has_state(objects.scene_store_effect_check, LV_STATE_CHECKED)) {
            group_bits |= (1U << 5);
        }
    }

    scene_manager_save_staged(s_store_slot, name, group_bits, s_store_color_hex);
    close_scene_store_modal();
    ui_custom_update_scene_buttons();
}

static void scene_mgr_ui_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;

    if (!display_lvgl_lock(100)) {
        return;
    }
    ui_custom_update_scene_buttons();
    display_lvgl_unlock();
}

static void style_fade_slider(lv_obj_t *slider, lv_obj_t *value_label, const char *prefix, uint16_t fade_time_ms)
{
    if (!slider) {
        return;
    }

    /* Style INDICATOR (filled bar) and KNOB (thumb) to match dark purple/pink theme */
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x33374d), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_set_style_bg_color(slider, lv_color_hex(0x8b63da), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_color(slider, lv_color_hex(0xec4887), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(slider, LV_GRAD_DIR_HOR, LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_DEFAULT);

    lv_obj_set_style_bg_color(slider, lv_color_hex(0xec4887), LV_PART_KNOB | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(slider, lv_color_hex(0xff9ec4), LV_PART_KNOB | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(slider, 2, LV_PART_KNOB | LV_STATE_DEFAULT);

    lv_slider_set_value(slider, (int32_t)fade_time_ms, LV_ANIM_OFF);
    if (value_label) {
        lv_label_set_text_fmt(value_label, "%s: %u ms", prefix, (unsigned)fade_time_ms);
    }
}

void ui_custom_init(void)
{
    style_setup_tabview(objects.setup_tab_view);
    style_dropdown(objects.setup_wifi_ssid_drop_down);

    device_config_t cfg;
    storage_get_device_config(&cfg);
    style_fade_slider(objects.setup_general_fade_time_slider,
                      objects.setup_general_fade_time_value_label,
                      "Fade", cfg.fade_time_ms);
    style_fade_slider(objects.setup_general_blackout_fade_time_slider,
                      objects.setup_general_blackout_fade_time_value_label,
                      "BO Fade", cfg.blackout_fade_time_ms);
    init_ssid_dropdown_placeholder(&cfg);
    update_diag_ip_labels();

    s_wifi_enable_switch = find_wifi_enable_switch();
    if (s_wifi_enable_switch) {
        if (cfg.wifi_enabled) {
            lv_obj_add_state(s_wifi_enable_switch, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(s_wifi_enable_switch, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(s_wifi_enable_switch, wifi_enable_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }
    set_wifi_rows_visible(cfg.wifi_enabled);

    if (objects.setup_wifi_ssid_drop_down) {
        lv_obj_add_event_cb(objects.setup_wifi_ssid_drop_down, wifi_ssid_dropdown_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    if (objects.setup_wifi_connect_btn) {
        lv_obj_set_style_opa(objects.setup_wifi_connect_btn, LV_OPA_40, LV_PART_MAIN | LV_STATE_DISABLED);
        lv_obj_add_event_cb(objects.setup_wifi_connect_btn, wifi_connect_btn_cb, LV_EVENT_CLICKED, NULL);
        update_connect_btn_state();
    }

    esp_event_handler_instance_register(
        WIFI_MGR_EVENTS, ESP_EVENT_ANY_ID, wifi_mgr_ui_event_handler, NULL, NULL);
    esp_event_handler_instance_register(
        SCENE_EVENTS, ESP_EVENT_ANY_ID, scene_mgr_ui_event_handler, NULL, NULL);

    ui_custom_update_scene_buttons();

    /* Wire up Store Scene modal controls */
    if (objects.scene_store_all_check) {
        lv_obj_add_event_cb(objects.scene_store_all_check, scene_store_all_check_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }
    lv_obj_t *const group_checks[] = {
        objects.scene_store_mh_pos_check,
        objects.scene_store_mh_light_check,
        objects.scene_store_spots_check,
        objects.scene_store_front_check,
        objects.scene_store_back_check,
        objects.scene_store_effect_check,
    };
    for (size_t i = 0; i < sizeof(group_checks) / sizeof(group_checks[0]); i++) {
        if (group_checks[i]) {
            lv_obj_add_event_cb(group_checks[i], scene_store_group_check_cb, LV_EVENT_VALUE_CHANGED, NULL);
        }
    }
    for (size_t i = 0; i < 12; i++) {
        lv_obj_t *btn = get_color_swatch_btn(i);
        if (btn) {
            lv_obj_set_style_bg_color(btn, lv_color_hex(get_color_swatch_hex(i)), LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_add_event_cb(btn, scene_store_color_btn_cb, LV_EVENT_CLICKED, NULL);
        }
    }
    if (objects.scene_store_cancel_btn) {
        lv_obj_add_event_cb(objects.scene_store_cancel_btn, scene_store_cancel_cb, LV_EVENT_CLICKED, NULL);
    }
    if (objects.scene_store_save_btn) {
        lv_obj_add_event_cb(objects.scene_store_save_btn, scene_store_save_cb, LV_EVENT_CLICKED, NULL);
    }

    /* Periodic (1 s) refresh of live sACN diagnostics (runs in LVGL task context) */
    update_diag_artnet_labels();
    lv_timer_create(diag_refresh_timer_cb, 1000, NULL);

    status_indicator_init();
}
