// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "scene_manager.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "artnet.h"

static const char *TAG = "scene_mgr";

ESP_EVENT_DEFINE_BASE(SCENE_EVENTS);

typedef struct {
    uint8_t start_values[DMX_UNIVERSE_SIZE];
    uint8_t target_values[DMX_UNIVERSE_SIZE];
    uint8_t active_mask[DMX_MASK_BYTES];
    int64_t start_time_us;
    int64_t duration_us;
    bool    is_fading;
} fader_engine_t;

typedef struct {
    uint16_t current_scale_256; /* 0 = full blackout, 256 = 100% output */
    uint16_t start_scale_256;
    uint16_t target_scale_256;
    int64_t  start_time_us;
    int64_t  duration_us;
    bool     is_fading;
} blackout_fader_t;

static portMUX_TYPE          s_mux = portMUX_INITIALIZER_UNLOCKED;
static scene_manager_state_t s_state;
static uint8_t               s_output_buf[DMX_UNIVERSE_SIZE];
static uint8_t               s_frozen_snapshot[DMX_UNIVERSE_SIZE];
static dmx_preset_file_t     s_scratch_combined;
static dmx_preset_file_t     s_scratch_preset;
static fader_engine_t        s_fader;
static blackout_fader_t      s_bo_fader;

static bool masks_overlap(const uint8_t *a, const uint8_t *b)
{
    for (int i = 0; i < DMX_MASK_BYTES; i++) {
        if ((a[i] & b[i]) != 0) {
            return true;
        }
    }
    return false;
}

static void start_fader_locked(const dmx_preset_file_t *preset, uint32_t fade_ms)
{
    /* Finish any previous in-flight fade so rapid multi-scene taps don't leave channels mid-fade */
    if (s_fader.is_fading) {
        for (int ch = 0; ch < DMX_UNIVERSE_SIZE; ch++) {
            if (s_fader.active_mask[ch / 8] & (1U << (ch % 8))) {
                s_output_buf[ch] = s_fader.target_values[ch];
            }
        }
    }

    memcpy(s_fader.start_values, s_output_buf, DMX_UNIVERSE_SIZE);
    memcpy(s_fader.target_values, preset->dmx_values, DMX_UNIVERSE_SIZE);
    memcpy(s_fader.active_mask, preset->channel_mask, DMX_MASK_BYTES);

    if (fade_ms == 0) {
        for (int ch = 0; ch < DMX_UNIVERSE_SIZE; ch++) {
            if (preset->channel_mask[ch / 8] & (1U << (ch % 8))) {
                s_output_buf[ch] = preset->dmx_values[ch];
            }
        }
        s_fader.is_fading = false;
        s_state.is_fading = false;
        return;
    }

    s_fader.start_time_us = esp_timer_get_time();
    s_fader.duration_us = (int64_t)fade_ms * 1000LL;
    s_fader.is_fading = true;
    s_state.is_fading = true;
}

static void artnet_event_handler(void *arg, esp_event_base_t event_base,
                                 int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_data;

    if (event_id == ARTNET_EVENT_ONLINE) {
        taskENTER_CRITICAL(&s_mux);
        s_state.source_mode = SCENE_SOURCE_LIVE_SACN;
        s_fader.is_fading = false;
        s_state.is_fading = false;
        taskEXIT_CRITICAL(&s_mux);

        ESP_LOGI(TAG, "Failover -> LIVE_SACN");
        esp_event_post(SCENE_EVENTS, SCENE_EVENT_STATE_CHANGED, NULL, 0, 0);
    } else if (event_id == ARTNET_EVENT_OFFLINE) {
        device_config_t cfg;
        storage_get_device_config(&cfg);

        uint16_t target_mask = cfg.last_active_slots_mask;
        if (target_mask == 0 && cfg.default_fallback_scene >= 1 && cfg.default_fallback_scene <= STORAGE_MAX_SCENES) {
            target_mask = (uint16_t)(1U << (cfg.default_fallback_scene - 1));
        }

        memset(&s_scratch_combined, 0, sizeof(s_scratch_combined));
        uint16_t valid_mask = 0;

        for (uint8_t slot = 0; slot < STORAGE_MAX_SCENES; slot++) {
            if ((target_mask & (1U << slot)) == 0) {
                continue;
            }
            scene_meta_t meta;
            if (storage_get_scene_meta(slot, &meta) == ESP_OK &&
                !meta.is_empty &&
                storage_load_preset(slot, &s_scratch_preset) == ESP_OK) {
                valid_mask |= (uint16_t)(1U << slot);
                for (int ch = 0; ch < DMX_UNIVERSE_SIZE; ch++) {
                    if (s_scratch_preset.channel_mask[ch / 8] & (1U << (ch % 8))) {
                        s_scratch_combined.dmx_values[ch] = s_scratch_preset.dmx_values[ch];
                        s_scratch_combined.channel_mask[ch / 8] |= (uint8_t)(1U << (ch % 8));
                    }
                }
            }
        }

        taskENTER_CRITICAL(&s_mux);
        s_state.source_mode = SCENE_SOURCE_STANDALONE;
        s_state.active_slots_mask = valid_mask;
        if (valid_mask != 0) {
            uint32_t fade_ms = cfg.auto_fade_on_failover ? cfg.fade_time_ms : 0;
            start_fader_locked(&s_scratch_combined, fade_ms);
        }
        taskEXIT_CRITICAL(&s_mux);

        ESP_LOGW(TAG, "Failover -> STANDALONE (active_mask=0x%04X)", (unsigned)valid_mask);
        esp_event_post(SCENE_EVENTS, SCENE_EVENT_STATE_CHANGED, NULL, 0, 0);
    }
}

esp_err_t scene_manager_init(void)
{
    memset(&s_state, 0, sizeof(s_state));
    memset(s_output_buf, 0, sizeof(s_output_buf));
    memset(s_frozen_snapshot, 0, sizeof(s_frozen_snapshot));
    memset(&s_fader, 0, sizeof(s_fader));
    memset(&s_bo_fader, 0, sizeof(s_bo_fader));
    s_bo_fader.current_scale_256 = 256;
    s_bo_fader.start_scale_256   = 256;
    s_bo_fader.target_scale_256  = 256;

    device_config_t cfg;
    storage_get_device_config(&cfg);

    uint16_t init_mask = cfg.last_active_slots_mask;
    if (init_mask == 0 && cfg.last_active_scene >= 1 && cfg.last_active_scene <= STORAGE_MAX_SCENES) {
        init_mask = (uint16_t)(1U << (cfg.last_active_scene - 1));
    }

    uint16_t valid_mask = 0;
    for (uint8_t slot = 0; slot < STORAGE_MAX_SCENES; slot++) {
        if ((init_mask & (1U << slot)) == 0) {
            continue;
        }
        scene_meta_t meta;
        dmx_preset_file_t preset;
        if (storage_get_scene_meta(slot, &meta) == ESP_OK &&
            !meta.is_empty &&
            storage_load_preset(slot, &preset) == ESP_OK) {
            start_fader_locked(&preset, 0);
            valid_mask |= (uint16_t)(1U << slot);
        }
    }
    s_state.active_slots_mask = valid_mask;

    artnet_status_t st;
    artnet_get_status(&st);
    s_state.source_mode = st.online ? SCENE_SOURCE_LIVE_SACN : SCENE_SOURCE_STANDALONE;

    ESP_ERROR_CHECK(esp_event_handler_register(ARTNET_EVENTS, ESP_EVENT_ANY_ID,
                                               &artnet_event_handler, NULL));

    ESP_LOGI(TAG, "Initialized (mode=%s, active_mask=0x%03X)",
             (s_state.source_mode == SCENE_SOURCE_LIVE_SACN) ? "LIVE_SACN" : "STANDALONE",
             (unsigned)s_state.active_slots_mask);
    return ESP_OK;
}

esp_err_t scene_manager_recall(uint8_t slot_index)
{
    if (slot_index >= STORAGE_MAX_SCENES) {
        return ESP_ERR_INVALID_ARG;
    }

    scene_meta_t meta;
    dmx_preset_file_t preset;
    ESP_ERROR_CHECK_WITHOUT_ABORT(storage_get_scene_meta(slot_index, &meta));
    if (meta.is_empty) {
        ESP_LOGW(TAG, "Recall ignored: slot #%u is empty", (unsigned)(slot_index + 1));
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = storage_load_preset(slot_index, &preset);
    if (err != ESP_OK) {
        return err;
    }

    uint16_t cur_mask;
    scene_source_mode_t cur_mode;
    taskENTER_CRITICAL(&s_mux);
    cur_mask = s_state.active_slots_mask;
    cur_mode = s_state.source_mode;
    taskEXIT_CRITICAL(&s_mux);

    uint32_t fade_ms = storage_get_fade_time_ms();
    bool already_active = (cur_mode == SCENE_SOURCE_STANDALONE) && ((cur_mask & (1U << slot_index)) != 0);

    if (already_active) {
        /* Toggle OFF: fade this scene's masked channels back to 0 */
        dmx_preset_file_t zero_preset;
        memset(zero_preset.dmx_values, 0, sizeof(zero_preset.dmx_values));
        memcpy(zero_preset.channel_mask, preset.channel_mask, DMX_MASK_BYTES);

        taskENTER_CRITICAL(&s_mux);
        s_state.active_slots_mask &= (uint16_t)~(1U << slot_index);
        uint16_t updated_mask = s_state.active_slots_mask;
        start_fader_locked(&zero_preset, fade_ms);
        taskEXIT_CRITICAL(&s_mux);

        storage_set_active_scenes_async(updated_mask, 0);

        ESP_LOGI(TAG, "Deactivated slot #%u '%s' (fade=%lu ms)",
                 (unsigned)(slot_index + 1), meta.name, (unsigned long)fade_ms);
    } else {
        /* Activate: deselect any currently active scenes whose channel_mask overlaps */
        uint16_t new_mask = (cur_mode == SCENE_SOURCE_STANDALONE) ? cur_mask : 0;
        for (uint8_t other = 0; other < STORAGE_MAX_SCENES; other++) {
            if ((new_mask & (1U << other)) == 0) {
                continue;
            }
            dmx_preset_file_t other_preset;
            if (storage_load_preset(other, &other_preset) == ESP_OK &&
                masks_overlap(other_preset.channel_mask, preset.channel_mask)) {
                new_mask &= (uint16_t)~(1U << other);
            }
        }
        new_mask |= (uint16_t)(1U << slot_index);

        taskENTER_CRITICAL(&s_mux);
        /* If currently in LIVE_SACN, snapshot live sACN into s_output_buf as crossfade start */
        if (s_state.source_mode == SCENE_SOURCE_LIVE_SACN) {
            bool online = false;
            artnet_get_dmx(s_output_buf, &online);
        }
        s_state.source_mode = SCENE_SOURCE_STANDALONE;
        s_state.active_slots_mask = new_mask;
        start_fader_locked(&preset, fade_ms);
        taskEXIT_CRITICAL(&s_mux);

        storage_set_active_scenes_async(new_mask, (uint8_t)(slot_index + 1));

        ESP_LOGI(TAG, "Recalled slot #%u '%s' (fade=%lu ms, active_mask=0x%03X)",
                 (unsigned)(slot_index + 1), meta.name, (unsigned long)fade_ms,
                 (unsigned)new_mask);
    }

    esp_event_post(SCENE_EVENTS, SCENE_EVENT_STATE_CHANGED, NULL, 0, 0);
    return ESP_OK;
}

esp_err_t scene_manager_capture_staging(void)
{
    bool sacn_online = false;
    uint8_t sacn_buf[DMX_UNIVERSE_SIZE];
    artnet_get_dmx(sacn_buf, &sacn_online);

    taskENTER_CRITICAL(&s_mux);
    if (sacn_online) {
        memcpy(s_frozen_snapshot, sacn_buf, DMX_UNIVERSE_SIZE);
    } else {
        memcpy(s_frozen_snapshot, s_output_buf, DMX_UNIVERSE_SIZE);
    }
    taskEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Captured staging snapshot (source=%s, ch1..4=[%u,%u,%u,%u])",
             sacn_online ? "sACN" : "standalone",
             (unsigned)s_frozen_snapshot[0], (unsigned)s_frozen_snapshot[1],
             (unsigned)s_frozen_snapshot[2], (unsigned)s_frozen_snapshot[3]);
    return ESP_OK;
}

esp_err_t scene_manager_save_staged(uint8_t slot_index,
                                    const char *name,
                                    uint8_t group_selection_bits,
                                    uint32_t color_hex)
{
    if (slot_index >= STORAGE_MAX_SCENES) {
        return ESP_ERR_INVALID_ARG;
    }

    scene_meta_t meta;
    if (storage_get_scene_meta(slot_index, &meta) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }

    bool metadata_only = (group_selection_bits == 0) && !meta.is_empty;

    if (name != NULL && name[0] != '\0') {
        snprintf(meta.name, sizeof(meta.name), "%s", name);
    } else if (meta.is_empty || meta.name[0] == '\0') {
        snprintf(meta.name, sizeof(meta.name), "Scene %u", (unsigned)(slot_index + 1));
    }
    meta.color_hex = color_hex;
    meta.is_empty = false;

    dmx_preset_file_t preset;
    if (metadata_only && storage_load_preset(slot_index, &preset) == ESP_OK) {
        /* Preserve existing DMX values and channel_mask; only name & color are updated */
    } else {
        taskENTER_CRITICAL(&s_mux);
        memcpy(preset.dmx_values, s_frozen_snapshot, DMX_UNIVERSE_SIZE);
        taskEXIT_CRITICAL(&s_mux);

        storage_build_channel_mask(group_selection_bits, preset.channel_mask);
    }

    esp_err_t err = storage_save_preset_async(slot_index, &preset, &meta);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Saved slot #%u '%s' (groups=0x%02X)",
                 (unsigned)(slot_index + 1), meta.name, (unsigned)group_selection_bits);
        esp_event_post(SCENE_EVENTS, SCENE_EVENT_SAVED, &slot_index, sizeof(slot_index), 0);
    }
    return err;
}

esp_err_t scene_manager_delete_slot(uint8_t slot_index)
{
    if (slot_index >= STORAGE_MAX_SCENES) {
        return ESP_ERR_INVALID_ARG;
    }

    dmx_preset_file_t old_preset;
    bool had_preset = (storage_load_preset(slot_index, &old_preset) == ESP_OK);
    bool mask_changed = false;
    uint16_t updated_mask = 0;

    taskENTER_CRITICAL(&s_mux);
    if ((s_state.active_slots_mask & (1U << slot_index)) != 0) {
        s_state.active_slots_mask &= (uint16_t)~(1U << slot_index);
        updated_mask = s_state.active_slots_mask;
        mask_changed = true;
        if (had_preset) {
            for (int ch = 0; ch < DMX_UNIVERSE_SIZE; ch++) {
                if (old_preset.channel_mask[ch / 8] & (1U << (ch % 8))) {
                    s_output_buf[ch] = 0;
                }
            }
        }
    }
    taskEXIT_CRITICAL(&s_mux);

    if (mask_changed) {
        storage_set_active_scenes_async(updated_mask, 0);
    }

    esp_err_t err = storage_delete_preset_async(slot_index);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Deleted slot #%u (reset to empty)", (unsigned)(slot_index + 1));
        esp_event_post(SCENE_EVENTS, SCENE_EVENT_STATE_CHANGED, NULL, 0, 0);
    }
    return err;
}

void scene_manager_set_blackout(bool enabled)
{
    uint32_t fade_ms = storage_get_blackout_fade_time_ms();
    uint16_t target = enabled ? 0U : 256U;
    int64_t now_us = esp_timer_get_time();

    taskENTER_CRITICAL(&s_mux);
    s_state.blackout = enabled;
    if (fade_ms == 0 || s_bo_fader.current_scale_256 == target) {
        s_bo_fader.current_scale_256 = target;
        s_bo_fader.start_scale_256   = target;
        s_bo_fader.target_scale_256  = target;
        s_bo_fader.is_fading         = false;
    } else {
        s_bo_fader.start_scale_256  = s_bo_fader.current_scale_256;
        s_bo_fader.target_scale_256 = target;
        s_bo_fader.start_time_us    = now_us;
        s_bo_fader.duration_us      = (int64_t)fade_ms * 1000LL;
        s_bo_fader.is_fading        = true;
    }
    s_state.is_fading = s_fader.is_fading || s_bo_fader.is_fading;
    taskEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Blackout %s (fade=%lu ms)", enabled ? "ON" : "OFF", (unsigned long)fade_ms);
    esp_event_post(SCENE_EVENTS, SCENE_EVENT_STATE_CHANGED, NULL, 0, 0);
}

void scene_manager_toggle_source_mode(void)
{
    artnet_status_t st;
    artnet_get_status(&st);

    bool changed = false;
    scene_source_mode_t new_mode;

    taskENTER_CRITICAL(&s_mux);
    if (s_state.source_mode == SCENE_SOURCE_LIVE_SACN) {
        s_state.source_mode = SCENE_SOURCE_STANDALONE;
        new_mode = SCENE_SOURCE_STANDALONE;
        changed = true;
    } else if (st.online) {
        s_state.source_mode = SCENE_SOURCE_LIVE_SACN;
        s_fader.is_fading = false;
        s_state.is_fading = false;
        new_mode = SCENE_SOURCE_LIVE_SACN;
        changed = true;
    } else {
        new_mode = s_state.source_mode;
    }
    taskEXIT_CRITICAL(&s_mux);

    if (changed) {
        ESP_LOGI(TAG, "Manual mode toggle -> %s",
                 (new_mode == SCENE_SOURCE_LIVE_SACN) ? "LIVE_SACN" : "STANDALONE");
        esp_event_post(SCENE_EVENTS, SCENE_EVENT_STATE_CHANGED, NULL, 0, 0);
    }
}

void scene_manager_get_state(scene_manager_state_t *out_state)
{
    if (out_state == NULL) {
        return;
    }

    taskENTER_CRITICAL(&s_mux);
    *out_state = s_state;
    taskEXIT_CRITICAL(&s_mux);
}

void scene_manager_render_frame(uint8_t out_dmx_512[DMX_UNIVERSE_SIZE])
{
    if (out_dmx_512 == NULL) {
        return;
    }

    scene_source_mode_t mode;
    uint16_t bo_scale_256;
    int64_t now_us = esp_timer_get_time();

    taskENTER_CRITICAL(&s_mux);
    mode = s_state.source_mode;

    if (mode == SCENE_SOURCE_STANDALONE && s_fader.is_fading) {
        int64_t elapsed = now_us - s_fader.start_time_us;
        float progress = (s_fader.duration_us > 0)
                         ? ((float)elapsed / (float)s_fader.duration_us)
                         : 1.0f;
        if (progress >= 1.0f) {
            progress = 1.0f;
        } else if (progress < 0.0f) {
            progress = 0.0f;
        }

        for (int ch = 0; ch < DMX_UNIVERSE_SIZE; ch++) {
            if (s_fader.active_mask[ch / 8] & (1U << (ch % 8))) {
                int16_t delta = (int16_t)s_fader.target_values[ch] - (int16_t)s_fader.start_values[ch];
                s_output_buf[ch] = (uint8_t)(s_fader.start_values[ch] + (int16_t)(delta * progress));
            }
        }

        if (progress >= 1.0f) {
            s_fader.is_fading = false;
            s_state.is_fading = false;
        }
    }

    if (s_bo_fader.is_fading) {
        int64_t elapsed = now_us - s_bo_fader.start_time_us;
        if (elapsed >= s_bo_fader.duration_us || s_bo_fader.duration_us <= 0) {
            s_bo_fader.current_scale_256 = s_bo_fader.target_scale_256;
            s_bo_fader.is_fading = false;
        } else if (elapsed <= 0) {
            s_bo_fader.current_scale_256 = s_bo_fader.start_scale_256;
        } else {
            int32_t delta = (int32_t)s_bo_fader.target_scale_256 - (int32_t)s_bo_fader.start_scale_256;
            int32_t step = (int32_t)((delta * elapsed) / s_bo_fader.duration_us);
            int32_t val = (int32_t)s_bo_fader.start_scale_256 + step;
            if (val < 0) {
                val = 0;
            } else if (val > 256) {
                val = 256;
            }
            s_bo_fader.current_scale_256 = (uint16_t)val;
        }
    }
    s_state.is_fading = s_fader.is_fading || s_bo_fader.is_fading;
    bo_scale_256 = s_bo_fader.current_scale_256;

    if (mode == SCENE_SOURCE_STANDALONE && bo_scale_256 > 0) {
        memcpy(out_dmx_512, s_output_buf, DMX_UNIVERSE_SIZE);
    }
    taskEXIT_CRITICAL(&s_mux);

    if (bo_scale_256 == 0) {
        memset(out_dmx_512, 0, DMX_UNIVERSE_SIZE);
        return;
    }

    if (mode == SCENE_SOURCE_LIVE_SACN) {
        bool online = false;
        artnet_get_dmx(out_dmx_512, &online);
    }

    if (bo_scale_256 < 256) {
        for (int ch = 0; ch < DMX_UNIVERSE_SIZE; ch++) {
            out_dmx_512[ch] = (uint8_t)(((uint16_t)out_dmx_512[ch] * bo_scale_256) >> 8);
        }
    }
}
