// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "storage_service.h"
#include "storage_groups.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "storage";

#define NVS_NS_CONFIG       "art2dmx_cfg"
#define NVS_NS_SCENES       "art2dmx_scn"
#define CONFIG_VERSION      3

typedef enum {
    STORAGE_JOB_SAVE_DEVICE_CFG = 1,
    STORAGE_JOB_SAVE_SCENE_META,
    STORAGE_JOB_SAVE_PRESET_BLOB,
    STORAGE_JOB_SAVE_GROUPS,
} storage_job_type_t;

typedef struct {
    storage_job_type_t type;
    uint8_t            slot_index;
} storage_job_t;

static SemaphoreHandle_t s_cache_mutex = NULL;
static QueueHandle_t s_storage_queue = NULL;
static bool s_spiffs_mounted = false;

// In-RAM cached state for zero-latency access by UI and Core 0 engines
static device_config_t   s_device_cfg;
static scene_meta_t      s_scene_meta[STORAGE_MAX_SCENES];
static dmx_preset_file_t s_presets[STORAGE_MAX_SCENES];
static fixture_group_t   s_groups[STORAGE_MAX_GROUPS];

/* --------------------------------------------------------------------------
 * Default Factory Data (Matches Section 3.2 of Specification)
 * -------------------------------------------------------------------------- */

static void init_defaults_in_ram(void)
{
    memset(&s_device_cfg, 0, sizeof(s_device_cfg));
    s_device_cfg.version                 = CONFIG_VERSION;
    s_device_cfg.brightness_percent      = 100;
    s_device_cfg.failover_timeout_ms     = 1500;
    s_device_cfg.default_fallback_scene  = 1;
    s_device_cfg.auto_fade_on_failover   = true;
    s_device_cfg.artnet_universe         = 0;
    s_device_cfg.last_active_scene       = 1;
    s_device_cfg.wifi_enabled            = true;
    s_device_cfg.wifi_mode               = 0;
    s_device_cfg.fade_time_ms            = 2000;
    s_device_cfg.blackout_fade_time_ms   = 1000;
    s_device_cfg.last_active_slots_mask  = 0x0001;

    // Default 16 preset slots
    const scene_meta_t default_scenes[STORAGE_MAX_SCENES] = {
        { .id = 1,  .name = "Warmweiss Buehne", .fade_ms = 2000, .color_hex = 0xFFB300, .is_empty = false },
        { .id = 2,  .name = "Party Rot",        .fade_ms = 0,    .color_hex = 0xF43F5E, .is_empty = false },
        { .id = 3,  .name = "MH Position 1",    .fade_ms = 1500, .color_hex = 0x00E5FF, .is_empty = false },
        { .id = 4,  .name = "Band Solo",        .fade_ms = 2000, .color_hex = 0x8B5CF6, .is_empty = false },
        { .id = 5,  .name = "Pausenlicht",      .fade_ms = 2500, .color_hex = 0x10B981, .is_empty = false },
        { .id = 6,  .name = "Slot 6",           .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 7,  .name = "Slot 7",           .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 8,  .name = "Slot 8",           .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 9,  .name = "Slot 9",           .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 10, .name = "Slot 10",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 11, .name = "Slot 11",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 12, .name = "Slot 12",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 13, .name = "Slot 13",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 14, .name = "Slot 14",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 15, .name = "Slot 15",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
        { .id = 16, .name = "Slot 16",          .fade_ms = 1000, .color_hex = 0x64748B, .is_empty = true  },
    };
    memcpy(s_scene_meta, default_scenes, sizeof(default_scenes));

    // Initialize default presets (full mask 0xFF on non-empty slots with sample values)
    for (int i = 0; i < STORAGE_MAX_SCENES; i++) {
        memset(&s_presets[i], 0, sizeof(dmx_preset_file_t));
        if (!s_scene_meta[i].is_empty) {
            memset(s_presets[i].channel_mask, 0xFF, DMX_MASK_BYTES);
            for (int ch = 0; ch < 16; ch++) {
                s_presets[i].dmx_values[ch] = (uint8_t)((i + 1) * 40);
            }
        }
    }

    // Fixture groups from dot2 showfile (bit 0=MH, 1=Spots, 2=Front, 3=Back, 4=Effect)
    storage_groups_init_defaults(s_groups);
}

/* --------------------------------------------------------------------------
 * Low-Level NVS & SPIFFS Persistence Helpers
 * -------------------------------------------------------------------------- */

static esp_err_t write_device_cfg_to_nvs(const device_config_t *cfg)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS_CONFIG, NVS_READWRITE, &h), TAG, "nvs_open cfg failed");
    esp_err_t err = nvs_set_blob(h, "dev_cfg", cfg, sizeof(device_config_t));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static esp_err_t write_scene_meta_to_nvs_and_spiffs(const scene_meta_t meta[STORAGE_MAX_SCENES])
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS_SCENES, NVS_READWRITE, &h), TAG, "nvs_open scenes failed");
    esp_err_t err = nvs_set_blob(h, "meta_all", meta, sizeof(scene_meta_t) * STORAGE_MAX_SCENES);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);

    // Also export human-readable /spiffs/meta.json per Section 3.2
    if (s_spiffs_mounted) {
        FILE *f = fopen("/spiffs/meta.json", "w");
        if (f) {
            fprintf(f, "{\n  \"version\": %lu,\n  \"failover_timeout_ms\": %u,\n  \"default_fallback_scene\": %u,\n  \"scenes\": [\n",
                    (unsigned long)s_device_cfg.version,
                    (unsigned)s_device_cfg.failover_timeout_ms,
                    (unsigned)s_device_cfg.default_fallback_scene);
            for (int i = 0; i < STORAGE_MAX_SCENES; i++) {
                fprintf(f, "    { \"id\": %u, \"name\": \"%s\", \"fade_ms\": %lu, \"color\": \"#%06lX\", \"is_empty\": %s }%s\n",
                        (unsigned)meta[i].id,
                        meta[i].name,
                        (unsigned long)meta[i].fade_ms,
                        (unsigned long)meta[i].color_hex,
                        meta[i].is_empty ? "true" : "false",
                        (i + 1 < STORAGE_MAX_SCENES) ? "," : "");
            }
            fprintf(f, "  ]\n}\n");
            fclose(f);
        }
    }
    return err;
}

static esp_err_t write_preset_blob_to_nvs_and_spiffs(uint8_t slot_index, const dmx_preset_file_t *preset)
{
    if (slot_index >= STORAGE_MAX_SCENES) {
        return ESP_ERR_INVALID_ARG;
    }

    char key[16];
    snprintf(key, sizeof(key), "s_%02u", (unsigned)(slot_index + 1));

    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS_SCENES, NVS_READWRITE, &h), TAG, "nvs_open scenes failed");
    esp_err_t err = nvs_set_blob(h, key, preset, sizeof(dmx_preset_file_t));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);

    // Also mirror 576-byte binary file to /spiffs/s_XX.bin per Section 3.1
    if (s_spiffs_mounted) {
        char path[32];
        snprintf(path, sizeof(path), "/spiffs/s_%02u.bin", (unsigned)(slot_index + 1));
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(preset, 1, sizeof(dmx_preset_file_t), f);
            fclose(f);
        }
    }

    ESP_LOGI(TAG, "Saved preset slot #%02u (576 B) to NVS + SPIFFS", (unsigned)(slot_index + 1));
    return err;
}

static void load_all_from_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_CONFIG, NVS_READONLY, &h) == ESP_OK) {
        device_config_t loaded_cfg = s_device_cfg;
        size_t len = 0;
        bool need_migrate_write = false;
        if (nvs_get_blob(h, "dev_cfg", NULL, &len) == ESP_OK &&
            len > 0 && len <= sizeof(loaded_cfg) &&
            nvs_get_blob(h, "dev_cfg", &loaded_cfg, &len) == ESP_OK &&
            loaded_cfg.version == CONFIG_VERSION) {
            if (len < sizeof(loaded_cfg)) {
                if (loaded_cfg.last_active_scene >= 1 && loaded_cfg.last_active_scene <= STORAGE_MAX_SCENES) {
                    loaded_cfg.last_active_slots_mask = (uint16_t)(1U << (loaded_cfg.last_active_scene - 1));
                }
                need_migrate_write = true;
            }
            if (loaded_cfg.fade_time_ms > 5000) {
                loaded_cfg.fade_time_ms = 2000;
            }
            if (loaded_cfg.blackout_fade_time_ms > 5000) {
                loaded_cfg.blackout_fade_time_ms = 1000;
            }
            s_device_cfg = loaded_cfg;
            nvs_close(h);
            if (need_migrate_write) {
                write_device_cfg_to_nvs(&s_device_cfg);
            }
            ESP_LOGI(TAG, "Loaded device config from NVS (ssid='%s', fade=%u ms, bo_fade=%u ms, active_mask=0x%04X)",
                     s_device_cfg.wifi_ssid,
                     (unsigned)s_device_cfg.fade_time_ms,
                     (unsigned)s_device_cfg.blackout_fade_time_ms,
                     (unsigned)s_device_cfg.last_active_slots_mask);
        } else {
            nvs_close(h);
            ESP_LOGI(TAG, "No existing NVS device config found; persisting defaults");
            write_device_cfg_to_nvs(&s_device_cfg);
        }
    }

    if (nvs_open(NVS_NS_SCENES, NVS_READONLY, &h) == ESP_OK) {
        size_t meta_len = 0;
        if (nvs_get_blob(h, "meta_all", NULL, &meta_len) == ESP_OK &&
            meta_len > 0 && meta_len <= sizeof(s_scene_meta) &&
            (meta_len % sizeof(scene_meta_t)) == 0 &&
            nvs_get_blob(h, "meta_all", s_scene_meta, &meta_len) == ESP_OK) {
            ESP_LOGI(TAG, "Loaded %u scene metadata entries from NVS",
                     (unsigned)(meta_len / sizeof(scene_meta_t)));
            if (meta_len < sizeof(s_scene_meta)) {
                write_scene_meta_to_nvs_and_spiffs(s_scene_meta);
            }
        } else {
            write_scene_meta_to_nvs_and_spiffs(s_scene_meta);
        }

        for (uint8_t i = 0; i < STORAGE_MAX_SCENES; i++) {
            char key[16];
            snprintf(key, sizeof(key), "s_%02u", (unsigned)(i + 1));
            size_t blob_len = sizeof(dmx_preset_file_t);
            if (nvs_get_blob(h, key, &s_presets[i], &blob_len) != ESP_OK ||
                blob_len != sizeof(dmx_preset_file_t)) {
                write_preset_blob_to_nvs_and_spiffs(i, &s_presets[i]);
            }
        }
        nvs_close(h);
    } else {
        // First boot: initialize scene namespace
        write_scene_meta_to_nvs_and_spiffs(s_scene_meta);
        for (uint8_t i = 0; i < STORAGE_MAX_SCENES; i++) {
            write_preset_blob_to_nvs_and_spiffs(i, &s_presets[i]);
        }
    }
}

/* --------------------------------------------------------------------------
 * TaskStorage Worker on Core 1 (Priority 1 - Spec Section 5)
 * -------------------------------------------------------------------------- */

static void storage_worker_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "TaskStorage started on Core %d", xPortGetCoreID());

    storage_job_t job;
    while (1) {
        if (xQueueReceive(s_storage_queue, &job, portMAX_DELAY) == pdTRUE) {
            if (job.type == STORAGE_JOB_SAVE_DEVICE_CFG) {
                device_config_t cfg_copy;
                xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
                cfg_copy = s_device_cfg;
                xSemaphoreGive(s_cache_mutex);
                write_device_cfg_to_nvs(&cfg_copy);
            } else if (job.type == STORAGE_JOB_SAVE_SCENE_META) {
                scene_meta_t meta_copy[STORAGE_MAX_SCENES];
                xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
                memcpy(meta_copy, s_scene_meta, sizeof(meta_copy));
                xSemaphoreGive(s_cache_mutex);
                write_scene_meta_to_nvs_and_spiffs(meta_copy);
            } else if (job.type == STORAGE_JOB_SAVE_PRESET_BLOB && job.slot_index < STORAGE_MAX_SCENES) {
                dmx_preset_file_t preset_copy;
                scene_meta_t meta_copy[STORAGE_MAX_SCENES];
                xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
                preset_copy = s_presets[job.slot_index];
                memcpy(meta_copy, s_scene_meta, sizeof(meta_copy));
                xSemaphoreGive(s_cache_mutex);
                write_preset_blob_to_nvs_and_spiffs(job.slot_index, &preset_copy);
                write_scene_meta_to_nvs_and_spiffs(meta_copy);
            } else if (job.type == STORAGE_JOB_SAVE_GROUPS) {
                fixture_group_t groups_copy[STORAGE_MAX_GROUPS];
                xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
                memcpy(groups_copy, s_groups, sizeof(groups_copy));
                xSemaphoreGive(s_cache_mutex);
                storage_groups_write_spiffs(groups_copy, s_spiffs_mounted);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

esp_err_t storage_service_init(void)
{
    s_cache_mutex = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_cache_mutex != NULL, ESP_ERR_NO_MEM, TAG, "Failed to create storage mutex");

    s_storage_queue = xQueueCreate(16, sizeof(storage_job_t));
    ESP_RETURN_ON_FALSE(s_storage_queue != NULL, ESP_ERR_NO_MEM, TAG, "Failed to create storage queue");

    // 1. Initialize NVS Flash
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing and re-initializing NVS partition...");
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "nvs_flash_erase failed");
        ret = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(ret, TAG, "nvs_flash_init failed");

    // 2. Mount SPIFFS (/spiffs) partition ("storage")
    esp_vfs_spiffs_conf_t spiffs_conf = {
        .base_path = "/spiffs",
        .partition_label = "storage",
        .max_files = 8,
        .format_if_mount_failed = true,
    };
    esp_err_t spiffs_err = esp_vfs_spiffs_register(&spiffs_conf);
    if (spiffs_err == ESP_OK) {
        s_spiffs_mounted = true;
        size_t total = 0, used = 0;
        esp_spiffs_info("storage", &total, &used);
        ESP_LOGI(TAG, "SPIFFS mounted at /spiffs (total=%u KB, used=%u KB)",
                 (unsigned)(total / 1024), (unsigned)(used / 1024));
    } else {
        ESP_LOGW(TAG, "SPIFFS mount skipped (%s); running on NVS persistence", esp_err_to_name(spiffs_err));
    }

    // 3. Populate defaults then overlay saved NVS data & /spiffs/groups.json
    init_defaults_in_ram();
    load_all_from_nvs();
    storage_groups_load_or_write_defaults(s_groups, s_spiffs_mounted);

    // 4. Spawn TaskStorage on Core 1, Priority 1 (per Specification Section 5)
    BaseType_t ok = xTaskCreatePinnedToCore(storage_worker_task, "TaskStorage", 4096, NULL, 1, NULL, 1);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "Failed to spawn TaskStorage");

    return ESP_OK;
}

void storage_get_device_config(device_config_t *out_cfg)
{
    if (!out_cfg) {
        return;
    }
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    *out_cfg = s_device_cfg;
    xSemaphoreGive(s_cache_mutex);
}

esp_err_t storage_save_device_config_async(const device_config_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    s_device_cfg = *cfg;
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_DEVICE_CFG,
        .slot_index = 0,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t storage_set_brightness_async(uint8_t brightness_percent)
{
    if (brightness_percent < 5) {
        brightness_percent = 5;
    } else if (brightness_percent > 100) {
        brightness_percent = 100;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    if (s_device_cfg.brightness_percent == brightness_percent) {
        xSemaphoreGive(s_cache_mutex);
        return ESP_OK;
    }
    s_device_cfg.brightness_percent = brightness_percent;
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_DEVICE_CFG,
        .slot_index = 0,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

uint16_t storage_get_fade_time_ms(void)
{
    uint16_t fade_ms;
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    fade_ms = s_device_cfg.fade_time_ms;
    xSemaphoreGive(s_cache_mutex);
    return fade_ms;
}

esp_err_t storage_set_fade_time_async(uint16_t fade_time_ms)
{
    if (fade_time_ms > 5000) {
        fade_time_ms = 5000;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    if (s_device_cfg.fade_time_ms == fade_time_ms) {
        xSemaphoreGive(s_cache_mutex);
        return ESP_OK;
    }
    s_device_cfg.fade_time_ms = fade_time_ms;
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_DEVICE_CFG,
        .slot_index = 0,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

uint16_t storage_get_blackout_fade_time_ms(void)
{
    uint16_t fade_ms;
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    fade_ms = s_device_cfg.blackout_fade_time_ms;
    xSemaphoreGive(s_cache_mutex);
    return fade_ms;
}

esp_err_t storage_set_blackout_fade_time_async(uint16_t fade_time_ms)
{
    if (fade_time_ms > 5000) {
        fade_time_ms = 5000;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    if (s_device_cfg.blackout_fade_time_ms == fade_time_ms) {
        xSemaphoreGive(s_cache_mutex);
        return ESP_OK;
    }
    s_device_cfg.blackout_fade_time_ms = fade_time_ms;
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_DEVICE_CFG,
        .slot_index = 0,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t storage_set_active_scenes_async(uint16_t active_slots_mask, uint8_t last_active_scene_1based)
{
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    bool same = (s_device_cfg.last_active_slots_mask == active_slots_mask) &&
                (last_active_scene_1based == 0 || s_device_cfg.last_active_scene == last_active_scene_1based);
    if (same) {
        xSemaphoreGive(s_cache_mutex);
        return ESP_OK;
    }
    s_device_cfg.last_active_slots_mask = active_slots_mask;
    if (last_active_scene_1based >= 1 && last_active_scene_1based <= STORAGE_MAX_SCENES) {
        s_device_cfg.last_active_scene = last_active_scene_1based;
        s_device_cfg.default_fallback_scene = last_active_scene_1based;
    }
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_DEVICE_CFG,
        .slot_index = 0,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t storage_get_scene_meta(uint8_t slot_index, scene_meta_t *out_meta)
{
    if (slot_index >= STORAGE_MAX_SCENES || !out_meta) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    *out_meta = s_scene_meta[slot_index];
    xSemaphoreGive(s_cache_mutex);
    return ESP_OK;
}

esp_err_t storage_load_preset(uint8_t slot_index, dmx_preset_file_t *out_preset)
{
    if (slot_index >= STORAGE_MAX_SCENES || !out_preset) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    *out_preset = s_presets[slot_index];
    xSemaphoreGive(s_cache_mutex);
    return ESP_OK;
}

esp_err_t storage_save_preset_async(uint8_t slot_index,
                                    const dmx_preset_file_t *preset,
                                    const scene_meta_t *meta)
{
    if (slot_index >= STORAGE_MAX_SCENES || !preset) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    s_presets[slot_index] = *preset;
    if (meta) {
        s_scene_meta[slot_index] = *meta;
    }
    s_scene_meta[slot_index].is_empty = false;
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_PRESET_BLOB,
        .slot_index = slot_index,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t storage_delete_preset_async(uint8_t slot_index)
{
    if (slot_index >= STORAGE_MAX_SCENES) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    memset(&s_presets[slot_index], 0, sizeof(dmx_preset_file_t));
    s_scene_meta[slot_index].id = (uint8_t)(slot_index + 1);
    snprintf(s_scene_meta[slot_index].name, sizeof(s_scene_meta[slot_index].name),
             "Slot %u", (unsigned)(slot_index + 1));
    s_scene_meta[slot_index].fade_ms = 1000;
    s_scene_meta[slot_index].color_hex = 0x64748B;
    s_scene_meta[slot_index].is_empty = true;
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_PRESET_BLOB,
        .slot_index = slot_index,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t storage_rename_scene_async(uint8_t slot_index, const char *new_name)
{
    if (slot_index >= STORAGE_MAX_SCENES || !new_name) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    snprintf(s_scene_meta[slot_index].name, sizeof(s_scene_meta[slot_index].name), "%s", new_name);
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = {
        .type = STORAGE_JOB_SAVE_SCENE_META,
        .slot_index = slot_index,
    };
    return (xQueueSend(s_storage_queue, &job, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t storage_get_fixture_group(uint8_t group_index, fixture_group_t *out_group)
{
    if (group_index >= STORAGE_MAX_GROUPS || !out_group) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    *out_group = s_groups[group_index];
    xSemaphoreGive(s_cache_mutex);
    return ESP_OK;
}

esp_err_t storage_save_groups_async(const fixture_group_t groups[STORAGE_MAX_GROUPS])
{
    if (!groups) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    memcpy(s_groups, groups, sizeof(s_groups));
    xSemaphoreGive(s_cache_mutex);

    storage_job_t job = { .type = STORAGE_JOB_SAVE_GROUPS, .slot_index = 0 };
    if (xQueueSend(s_storage_queue, &job, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGW(TAG, "Storage queue full; groups write deferred");
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t storage_import_groups_json(const char *json_str)
{
    fixture_group_t parsed[STORAGE_MAX_GROUPS];
    esp_err_t err = storage_groups_parse_json(json_str, parsed);
    if (err != ESP_OK) {
        return err;
    }
    return storage_save_groups_async(parsed);
}

char *storage_export_groups_json(void)
{
    fixture_group_t groups_copy[STORAGE_MAX_GROUPS];
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    memcpy(groups_copy, s_groups, sizeof(groups_copy));
    xSemaphoreGive(s_cache_mutex);

    return storage_groups_format_json(groups_copy);
}

static void set_channel_bit(uint8_t mask[DMX_MASK_BYTES], uint16_t dmx_ch_1based)
{
    if (dmx_ch_1based >= 1 && dmx_ch_1based <= DMX_UNIVERSE_SIZE) {
        uint16_t ch0 = dmx_ch_1based - 1;
        mask[ch0 / 8] |= (uint8_t)(1U << (ch0 % 8));
    }
}

void storage_build_channel_mask(uint8_t group_selection_bits, uint8_t out_mask_64[DMX_MASK_BYTES])
{
    if (group_selection_bits == 0xFF) {
        memset(out_mask_64, 0xFF, DMX_MASK_BYTES);
        return;
    }

    memset(out_mask_64, 0x00, DMX_MASK_BYTES);
    xSemaphoreTake(s_cache_mutex, portMAX_DELAY);
    for (uint8_t g = 0; g < STORAGE_MAX_GROUPS; g++) {
        if ((group_selection_bits & (1U << g)) == 0 || s_groups[g].id == 0) {
            continue;
        }
        for (uint8_t r = 0; r < s_groups[g].range_count; r++) {
            uint16_t start = s_groups[g].ranges[r].start;
            uint16_t end   = s_groups[g].ranges[r].end;
            if (start >= 1 && end >= start && end <= DMX_UNIVERSE_SIZE) {
                for (uint16_t ch = start; ch <= end; ch++) {
                    set_channel_bit(out_mask_64, ch);
                }
            }
        }
        for (uint8_t s = 0; s < s_groups[g].single_count; s++) {
            set_channel_bit(out_mask_64, s_groups[g].single_channels[s]);
        }
    }
    xSemaphoreGive(s_cache_mutex);
}
