// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "status_indicator.h"

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "esp_timer.h"
#include "screens.h"
#include "artnet.h"
#include "scene_manager.h"

#define STATUS_TIMER_PERIOD_MS      50
#define STATUS_BLINK_SLOW_HALF_MS   250     /* 2 Hz (0..15 fps) */
#define STATUS_BLINK_FAST_HALF_MS   100     /* 5 Hz (> 15 fps) */
#define STATUS_RX_ACTIVE_HOLD_MS    600     /* Keep blinking for 600 ms after last RX packet */

#define COLOR_LED_OFFLINE           0x6D6D6D
#define COLOR_LED_ONLINE            0x10B981

static bool     s_initialized = false;
static bool     s_prev_online = false;
static bool     s_prev_sending_local = false;
static bool     s_led_on = true;
static uint32_t s_last_rx_packets = 0;
static int64_t  s_last_rx_change_ms = 0;
static int64_t  s_last_toggle_ms = 0;

static void apply_to_top_bars(bool online, bool sending_local, bool led_on, bool update_mode_and_text)
{
    lv_obj_t *const btns[2] = {
        objects.obj0__status_btn,
        objects.obj17__status_btn,
    };
    lv_obj_t *const leds[2] = {
        objects.obj0__status_led,
        objects.obj17__status_led,
    };
    lv_obj_t *const labels[2] = {
        objects.obj0__status_label,
        objects.obj17__status_label,
    };

    if (update_mode_and_text) {
        lv_color_t col = lv_color_hex(online ? COLOR_LED_ONLINE : COLOR_LED_OFFLINE);
        const char *txt;
        if (!sending_local) {
            txt = "offline/receiving";
        } else if (online) {
            txt = "online/receiving";
        } else {
            txt = "online";
        }

        for (int i = 0; i < 2; i++) {
            if (btns[i]) {
                if (sending_local) {
                    lv_obj_add_state(btns[i], LV_STATE_CHECKED);
                } else {
                    lv_obj_remove_state(btns[i], LV_STATE_CHECKED);
                }
            }
            if (leds[i]) {
                lv_led_set_color(leds[i], col);
            }
            if (labels[i]) {
                lv_label_set_text(labels[i], txt);
            }
        }
    }

    for (int i = 0; i < 2; i++) {
        if (leds[i]) {
            if (led_on) {
                lv_led_on(leds[i]);
            } else {
                lv_led_off(leds[i]);
            }
        }
    }
}

static void status_timer_cb(lv_timer_t *t)
{
    (void)t;

    uint32_t fps = 0;
    uint32_t rx_packets = 0;
    bool online = artnet_get_link_info(&fps, &rx_packets);

    scene_manager_state_t sm_state;
    scene_manager_get_state(&sm_state);
    bool sending_local = (sm_state.source_mode == SCENE_SOURCE_STANDALONE);

    int64_t now_ms = esp_timer_get_time() / 1000LL;

    if (rx_packets != s_last_rx_packets) {
        s_last_rx_packets = rx_packets;
        s_last_rx_change_ms = now_ms;
    }

    bool state_changed = (online != s_prev_online) || (sending_local != s_prev_sending_local);
    s_prev_online = online;
    s_prev_sending_local = sending_local;

    if (!online) {
        if (state_changed || !s_led_on) {
            s_led_on = true;
            apply_to_top_bars(false, sending_local, true, state_changed);
        }
        return;
    }

    bool rx_active = (now_ms - s_last_rx_change_ms) <= STATUS_RX_ACTIVE_HOLD_MS;
    if (!rx_active) {
        if (state_changed || !s_led_on) {
            s_led_on = true;
            apply_to_top_bars(true, sending_local, true, state_changed);
        }
        return;
    }

    int64_t half_period_ms = (fps > 15) ? STATUS_BLINK_FAST_HALF_MS : STATUS_BLINK_SLOW_HALF_MS;
    bool toggled = false;

    if (state_changed) {
        s_led_on = false; /* Brief off-pulse immediately on packet arrival */
        s_last_toggle_ms = now_ms;
        toggled = true;
    } else if ((now_ms - s_last_toggle_ms) >= half_period_ms) {
        s_led_on = !s_led_on;
        s_last_toggle_ms = now_ms;
        toggled = true;
    }

    if (state_changed || toggled) {
        apply_to_top_bars(true, sending_local, s_led_on, state_changed);
    }
}

void status_indicator_init(void)
{
    if (s_initialized) {
        return;
    }
    s_initialized = true;

    uint32_t fps = 0;
    uint32_t rx_packets = 0;
    s_prev_online = artnet_get_link_info(&fps, &rx_packets);
    s_last_rx_packets = rx_packets;

    scene_manager_state_t sm_state;
    scene_manager_get_state(&sm_state);
    s_prev_sending_local = (sm_state.source_mode == SCENE_SOURCE_STANDALONE);
    s_led_on = true;

    apply_to_top_bars(s_prev_online, s_prev_sending_local, true, true);
    lv_timer_create(status_timer_cb, STATUS_TIMER_PERIOD_MS, NULL);
}
