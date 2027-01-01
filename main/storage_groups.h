// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "storage_service.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Populate `groups` with the compiled-in dot2 default fixture groups.
 */
void storage_groups_init_defaults(fixture_group_t groups[STORAGE_MAX_GROUPS]);

/**
 * @brief Load /spiffs/groups.json into `groups`; if missing or invalid, write `groups` as defaults.
 */
void storage_groups_load_or_write_defaults(fixture_group_t groups[STORAGE_MAX_GROUPS], bool spiffs_mounted);

/**
 * @brief Write `groups` to /spiffs/groups.json.
 */
esp_err_t storage_groups_write_spiffs(const fixture_group_t groups[STORAGE_MAX_GROUPS], bool spiffs_mounted);

/**
 * @brief Parse & validate a groups JSON string into `out_groups`.
 */
esp_err_t storage_groups_parse_json(const char *json_str, fixture_group_t out_groups[STORAGE_MAX_GROUPS]);

/**
 * @brief Format `groups` into a newly allocated JSON string (caller must free()).
 */
char *storage_groups_format_json(const fixture_group_t groups[STORAGE_MAX_GROUPS]);

#ifdef __cplusplus
}
#endif
