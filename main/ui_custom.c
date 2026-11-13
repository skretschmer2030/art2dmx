#include "ui_custom.h"
#include "ui/actions.h"
#include "ui/screens.h"
#include "display.h"
#include "storage_service.h"
#include "wifi_manager.h"
#include "artnet.h"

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

void ui_custom_init(void)
{
    style_setup_tabview(objects.setup_tab_view);
    style_dropdown(objects.setup_wifi_ssid_drop_down);

    device_config_t cfg;
    storage_get_device_config(&cfg);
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

    /* Periodic (1 s) refresh of live sACN diagnostics (runs in LVGL task context) */
    update_diag_artnet_labels();
    lv_timer_create(diag_refresh_timer_cb, 1000, NULL);
}
