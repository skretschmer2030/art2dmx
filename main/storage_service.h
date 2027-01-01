// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_MAX_SCENES          16
#define STORAGE_MAX_GROUPS          6
#define STORAGE_MAX_RANGES          8
#define STORAGE_MAX_SINGLE_CHS      4
#define DMX_UNIVERSE_SIZE           512
#define DMX_MASK_BYTES              64

/**
 * @brief 576-Byte binary preset structure (Section 3.3 of specification)
 */
#pragma pack(push, 1)
typedef struct {
    uint8_t dmx_values[DMX_UNIVERSE_SIZE];  // Raw DMX values (channels 1..512 -> index 0..511)
    uint8_t channel_mask[DMX_MASK_BYTES];   // Bitmask: bit (ch % 8) in byte (ch / 8)
} dmx_preset_file_t;
#pragma pack(pop)

_Static_assert(sizeof(dmx_preset_file_t) == 576, "dmx_preset_file_t must be exactly 576 bytes");

/**
 * @brief Persistent device configuration stored in NVS ("art2dmx_cfg")
 */
typedef struct {
    uint32_t version;
    uint8_t  brightness_percent;      // Backlight brightness (5..100%)
    uint16_t failover_timeout_ms;     // dot2 Art-Net watchdog timeout (default 1500 ms)
    uint8_t  default_fallback_scene;  // 1-based scene ID (1..6) recalled on failover
    bool     auto_fade_on_failover;   // Crossfade when transitioning to fallback scene
    uint16_t artnet_universe;         // Art-Net Port-Address / Universe (default 1)
    uint8_t  last_active_scene;       // Last active standalone preset (1..6)
    bool     wifi_enabled;            // Wi-Fi radio enabled on boot
    uint8_t  wifi_mode;               // 0=STA, 1=AP, 2=APSTA
    char     wifi_ssid[33];
    char     wifi_password[65];
    uint16_t fade_time_ms;            // Global scene crossfade duration in ms (0..5000 ms)
    uint16_t blackout_fade_time_ms;   // Blackout fade in/out duration in ms (0..5000 ms)
    uint16_t last_active_slots_mask;  // Bitmask of active standalone scene slots (bits 0..15)
} device_config_t;

/**
 * @brief Metadata for one of the 6 preset slots
 */
typedef struct {
    uint8_t  id;            // 1..6
    char     name[24];      // e.g. "Warmweiss Buehne"
    uint32_t fade_ms;       // 0..5000 ms
    uint32_t color_hex;     // 24-bit RGB hex color for UI tile accent
    bool     is_empty;      // true if slot has not been recorded yet
} scene_meta_t;

/**
 * @brief Channel range (1-based inclusive DMX channels, 1..512)
 */
typedef struct {
    uint16_t start;         // 1..512 (0 = unused)
    uint16_t end;           // 1..512
} dmx_channel_range_t;

/**
 * @brief Fixture group definition for selective snapshot masking
 */
typedef struct {
    uint8_t             id;
    char                name[24];
    dmx_channel_range_t ranges[STORAGE_MAX_RANGES];
    uint8_t             range_count;
    uint16_t            single_channels[STORAGE_MAX_SINGLE_CHS];
    uint8_t             single_count;
} fixture_group_t;

/**
 * @brief Initialize NVS, mount SPIFFS (/spiffs), load persistent device config,
 *        scene metadata, and presets into RAM, and start `TaskStorage` on Core 1.
 */
esp_err_t storage_service_init(void);

/**
 * @brief Get a copy of the current persistent device configuration.
 */
void storage_get_device_config(device_config_t *out_cfg);

/**
 * @brief Update the persistent device configuration in RAM and queue an async NVS commit.
 */
esp_err_t storage_save_device_config_async(const device_config_t *cfg);

/**
 * @brief Helper to update and persist backlight brightness in NVS asynchronously.
 */
esp_err_t storage_set_brightness_async(uint8_t brightness_percent);

/**
 * @brief Get or update the global scene crossfade time (0..5000 ms), persisted in NVS asynchronously.
 */
uint16_t storage_get_fade_time_ms(void);
esp_err_t storage_set_fade_time_async(uint16_t fade_time_ms);

/**
 * @brief Get or update the Blackout fade time (0..5000 ms), persisted in NVS asynchronously.
 */
uint16_t storage_get_blackout_fade_time_ms(void);
esp_err_t storage_set_blackout_fade_time_async(uint16_t fade_time_ms);

/**
 * @brief Persist the currently active scene slots bitmask and last active scene (1-based) in NVS asynchronously.
 */
esp_err_t storage_set_active_scenes_async(uint16_t active_slots_mask, uint8_t last_active_scene_1based);

/**
 * @brief Get metadata for a preset slot (slot_index: 0..5).
 */
esp_err_t storage_get_scene_meta(uint8_t slot_index, scene_meta_t *out_meta);

/**
 * @brief Load the 576-byte binary preset for a slot (slot_index: 0..5) from RAM cache.
 */
esp_err_t storage_load_preset(uint8_t slot_index, dmx_preset_file_t *out_preset);

/**
 * @brief Save a 576-byte binary preset and its metadata asynchronously via `TaskStorage`
 *        (persists to both NVS and `/spiffs/s_XX.bin`).
 */
esp_err_t storage_save_preset_async(uint8_t slot_index,
                                    const dmx_preset_file_t *preset,
                                    const scene_meta_t *meta);

/**
 * @brief Clear/delete a preset slot back to its uninitialized empty state and persist asynchronously.
 */
esp_err_t storage_delete_preset_async(uint8_t slot_index);

/**
 * @brief Rename a preset slot and persist metadata asynchronously.
 */
esp_err_t storage_rename_scene_async(uint8_t slot_index, const char *new_name);

/**
 * @brief Get a fixture group definition (group_index: 0..STORAGE_MAX_GROUPS-1).
 */
esp_err_t storage_get_fixture_group(uint8_t group_index, fixture_group_t *out_group);

/**
 * @brief Replace all fixture groups in RAM and persist to /spiffs/groups.json via TaskStorage.
 */
esp_err_t storage_save_groups_async(const fixture_group_t groups[STORAGE_MAX_GROUPS]);

/**
 * @brief Parse & validate a groups JSON string, update RAM cache, and persist to /spiffs/groups.json.
 */
esp_err_t storage_import_groups_json(const char *json_str);

/**
 * @brief Serialize the current fixture groups to a formatted JSON string (caller must free()).
 */
char *storage_export_groups_json(void);

/**
 * @brief Build a 64-byte (512-bit) channel mask from a bitmask of selected fixture groups.
 *
 * @param[in]  group_selection_bits Bit i = 1 includes group i; 0xFF includes all 512 channels.
 * @param[out] out_mask_64          Output 64-byte bitmask array.
 */
void storage_build_channel_mask(uint8_t group_selection_bits, uint8_t out_mask_64[DMX_MASK_BYTES]);

#ifdef __cplusplus
}
#endif
