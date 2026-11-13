#include "ui_custom.h"
#include "ui/screens.h"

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

void ui_custom_init(void)
{
    style_setup_tabview(objects.setup_tab_view);
    style_dropdown(objects.setup_wifi_ssid_drop_down);
}
