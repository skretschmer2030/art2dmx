// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "storage_groups.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_log.h"

static const char *TAG = "storage_groups";

#define GROUPS_JSON_PATH    "/spiffs/groups.json"
#define GROUPS_JSON_VERSION 3

/* --------------------------------------------------------------------------
 * Default Fixture Groups (from dot2 showfile)
 * -------------------------------------------------------------------------- */

void storage_groups_init_defaults(fixture_group_t groups[STORAGE_MAX_GROUPS])
{
    memset(groups, 0, sizeof(fixture_group_t) * STORAGE_MAX_GROUPS);

    // MH Pos: Pan/Tilt/Speed of MH 1..2 (91..95, 116..120) + H340FX 1..2 (171..175, 187..191)
    groups[0].id = 1;
    snprintf(groups[0].name, sizeof(groups[0].name), "MH Pos");
    groups[0].ranges[0] = (dmx_channel_range_t){ .start = 91,  .end = 95  };
    groups[0].ranges[1] = (dmx_channel_range_t){ .start = 116, .end = 120 };
    groups[0].ranges[2] = (dmx_channel_range_t){ .start = 171, .end = 175 };
    groups[0].ranges[3] = (dmx_channel_range_t){ .start = 187, .end = 191 };
    groups[0].range_count = 4;

    // MH Light: Dim/Shutter/Color/Zoom/Effect of MH 1..2 (96..115, 121..140) + H340FX 1..2 (176..186, 192..202)
    groups[1].id = 2;
    snprintf(groups[1].name, sizeof(groups[1].name), "MH Light");
    groups[1].ranges[0] = (dmx_channel_range_t){ .start = 96,  .end = 115 };
    groups[1].ranges[1] = (dmx_channel_range_t){ .start = 121, .end = 140 };
    groups[1].ranges[2] = (dmx_channel_range_t){ .start = 176, .end = 186 };
    groups[1].ranges[3] = (dmx_channel_range_t){ .start = 192, .end = 202 };
    groups[1].range_count = 4;

    // Spots: Spot (89) + Dim 1 (90) + Spot Kreuz (LED RGBW, 167..170)
    groups[2].id = 3;
    snprintf(groups[2].name, sizeof(groups[2].name), "Spots");
    groups[2].ranges[0] = (dmx_channel_range_t){ .start = 89,  .end = 90  };
    groups[2].ranges[1] = (dmx_channel_range_t){ .start = 167, .end = 170 };
    groups[2].range_count = 2;

    // Front: Front Light 1..4 (LED Theatre COB 200, 49..88)
    groups[3].id = 4;
    snprintf(groups[3].name, sizeof(groups[3].name), "Front");
    groups[3].ranges[0] = (dmx_channel_range_t){ .start = 49,  .end = 88  };
    groups[3].range_count = 1;

    // Back: Back Light 1..4 (LED Silent Par 6 QCL, 1..24) + 4 additional backlights (203..215, 216..228, 229..241, 242..254)
    groups[4].id = 5;
    snprintf(groups[4].name, sizeof(groups[4].name), "Back");
    groups[4].ranges[0] = (dmx_channel_range_t){ .start = 1,   .end = 24  };
    groups[4].ranges[1] = (dmx_channel_range_t){ .start = 203, .end = 254 };
    groups[4].range_count = 2;

    // Effect: Effect Light 1..4 (SeParQuad, 25..48) + xBrick 1..2 (141..166)
    groups[5].id = 6;
    snprintf(groups[5].name, sizeof(groups[5].name), "Effect");
    groups[5].ranges[0] = (dmx_channel_range_t){ .start = 25,  .end = 48  };
    groups[5].ranges[1] = (dmx_channel_range_t){ .start = 141, .end = 166 };
    groups[5].range_count = 2;
}

/* --------------------------------------------------------------------------
 * cJSON Serialization & Validation Helpers
 * -------------------------------------------------------------------------- */

static cJSON *groups_to_cjson(const fixture_group_t groups[STORAGE_MAX_GROUPS])
{
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        return NULL;
    }

    cJSON_AddNumberToObject(root, "version", GROUPS_JSON_VERSION);
    cJSON *arr = cJSON_AddArrayToObject(root, "groups");
    if (!arr) {
        cJSON_Delete(root);
        return NULL;
    }

    for (int g = 0; g < STORAGE_MAX_GROUPS; g++) {
        if (groups[g].id == 0) {
            continue;
        }
        cJSON *item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "id", groups[g].id);
        cJSON_AddStringToObject(item, "name", groups[g].name);

        cJSON *ranges = cJSON_AddArrayToObject(item, "ranges");
        for (uint8_t r = 0; r < groups[g].range_count; r++) {
            cJSON *robj = cJSON_CreateObject();
            cJSON_AddNumberToObject(robj, "start", groups[g].ranges[r].start);
            cJSON_AddNumberToObject(robj, "end", groups[g].ranges[r].end);
            cJSON_AddItemToArray(ranges, robj);
        }

        cJSON *singles = cJSON_AddArrayToObject(item, "single_channels");
        for (uint8_t s = 0; s < groups[g].single_count; s++) {
            cJSON_AddItemToArray(singles, cJSON_CreateNumber(groups[g].single_channels[s]));
        }

        cJSON_AddItemToArray(arr, item);
    }

    return root;
}

static bool parse_group_ranges(const cJSON *ranges_arr, fixture_group_t *out_group)
{
    if (!ranges_arr) {
        return true; // Optional
    }
    if (!cJSON_IsArray(ranges_arr)) {
        return false;
    }

    int count = cJSON_GetArraySize(ranges_arr);
    if (count > STORAGE_MAX_RANGES) {
        return false;
    }

    for (int i = 0; i < count; i++) {
        const cJSON *robj    = cJSON_GetArrayItem(ranges_arr, i);
        const cJSON *j_start = cJSON_GetObjectItemCaseSensitive(robj, "start");
        const cJSON *j_end   = cJSON_GetObjectItemCaseSensitive(robj, "end");
        if (!cJSON_IsNumber(j_start) || !cJSON_IsNumber(j_end)) {
            return false;
        }
        int start = j_start->valueint;
        int end   = j_end->valueint;
        if (start < 1 || end > DMX_UNIVERSE_SIZE || start > end) {
            return false;
        }
        out_group->ranges[out_group->range_count++] = (dmx_channel_range_t){
            .start = (uint16_t)start,
            .end   = (uint16_t)end,
        };
    }
    return true;
}

static bool parse_group_singles(const cJSON *singles_arr, fixture_group_t *out_group)
{
    if (!singles_arr) {
        return true; // Optional
    }
    if (!cJSON_IsArray(singles_arr)) {
        return false;
    }

    int count = cJSON_GetArraySize(singles_arr);
    if (count > STORAGE_MAX_SINGLE_CHS) {
        return false;
    }

    for (int i = 0; i < count; i++) {
        const cJSON *val = cJSON_GetArrayItem(singles_arr, i);
        if (!cJSON_IsNumber(val)) {
            return false;
        }
        int ch = val->valueint;
        if (ch < 1 || ch > DMX_UNIVERSE_SIZE) {
            return false;
        }
        out_group->single_channels[out_group->single_count++] = (uint16_t)ch;
    }
    return true;
}

/* --------------------------------------------------------------------------
 * Public Internal API
 * -------------------------------------------------------------------------- */

esp_err_t storage_groups_parse_json(const char *json_str, fixture_group_t out_groups[STORAGE_MAX_GROUPS])
{
    if (!json_str || !out_groups) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_Parse(json_str);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_ARG;
    }

    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "groups");
    int count = cJSON_IsArray(arr) ? cJSON_GetArraySize(arr) : 0;
    if (count < 1 || count > STORAGE_MAX_GROUPS) {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_ARG;
    }

    fixture_group_t parsed[STORAGE_MAX_GROUPS];
    memset(parsed, 0, sizeof(parsed));

    for (int i = 0; i < count; i++) {
        const cJSON *item   = cJSON_GetArrayItem(arr, i);
        const cJSON *j_id   = cJSON_GetObjectItemCaseSensitive(item, "id");
        const cJSON *j_name = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (!cJSON_IsObject(item) || !cJSON_IsNumber(j_id) ||
            !cJSON_IsString(j_name) || j_name->valuestring[0] == '\0') {
            cJSON_Delete(root);
            return ESP_ERR_INVALID_ARG;
        }

        int id = j_id->valueint;
        if (id < 1 || id > STORAGE_MAX_GROUPS) {
            cJSON_Delete(root);
            return ESP_ERR_INVALID_ARG;
        }

        parsed[i].id = (uint8_t)id;
        snprintf(parsed[i].name, sizeof(parsed[i].name), "%s", j_name->valuestring);

        if (!parse_group_ranges(cJSON_GetObjectItemCaseSensitive(item, "ranges"), &parsed[i]) ||
            !parse_group_singles(cJSON_GetObjectItemCaseSensitive(item, "single_channels"), &parsed[i])) {
            cJSON_Delete(root);
            return ESP_ERR_INVALID_ARG;
        }
    }

    cJSON_Delete(root);
    memcpy(out_groups, parsed, sizeof(parsed));
    return ESP_OK;
}

char *storage_groups_format_json(const fixture_group_t groups[STORAGE_MAX_GROUPS])
{
    cJSON *root = groups_to_cjson(groups);
    if (!root) {
        return NULL;
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    return text;
}

esp_err_t storage_groups_write_spiffs(const fixture_group_t groups[STORAGE_MAX_GROUPS], bool spiffs_mounted)
{
    if (!spiffs_mounted) {
        return ESP_ERR_INVALID_STATE;
    }

    char *text = storage_groups_format_json(groups);
    if (!text) {
        return ESP_ERR_NO_MEM;
    }

    FILE *f = fopen(GROUPS_JSON_PATH, "w");
    if (!f) {
        free(text);
        ESP_LOGE(TAG, "Failed to open %s for writing", GROUPS_JSON_PATH);
        return ESP_FAIL;
    }

    size_t len = strlen(text);
    size_t written = fwrite(text, 1, len, f);
    fclose(f);
    free(text);

    if (written != len) {
        ESP_LOGE(TAG, "Short write on %s", GROUPS_JSON_PATH);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Saved fixture groups to %s (%u bytes)", GROUPS_JSON_PATH, (unsigned)len);
    return ESP_OK;
}

void storage_groups_load_or_write_defaults(fixture_group_t groups[STORAGE_MAX_GROUPS], bool spiffs_mounted)
{
    if (!spiffs_mounted) {
        return;
    }

    FILE *f = fopen(GROUPS_JSON_PATH, "r");
    if (!f) {
        ESP_LOGI(TAG, "%s not found; writing default dot2 groups", GROUPS_JSON_PATH);
        storage_groups_write_spiffs(groups, true);
        return;
    }

    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (fsize <= 0 || fsize > 4096) {
        fclose(f);
        ESP_LOGW(TAG, "%s invalid size (%ld); restoring defaults", GROUPS_JSON_PATH, fsize);
        storage_groups_write_spiffs(groups, true);
        return;
    }

    char *buf = malloc((size_t)fsize + 1);
    if (!buf) {
        fclose(f);
        return;
    }

    size_t nread = fread(buf, 1, (size_t)fsize, f);
    fclose(f);
    buf[nread] = '\0';

    fixture_group_t loaded[STORAGE_MAX_GROUPS];
    cJSON *ver_root = cJSON_Parse(buf);
    const cJSON *j_ver = ver_root ? cJSON_GetObjectItemCaseSensitive(ver_root, "version") : NULL;
    int file_ver = cJSON_IsNumber(j_ver) ? j_ver->valueint : 0;
    cJSON_Delete(ver_root);

    if (file_ver == GROUPS_JSON_VERSION && storage_groups_parse_json(buf, loaded) == ESP_OK) {
        memcpy(groups, loaded, sizeof(fixture_group_t) * STORAGE_MAX_GROUPS);
        ESP_LOGI(TAG, "Loaded fixture groups from %s (v%d)", GROUPS_JSON_PATH, file_ver);
    } else {
        ESP_LOGW(TAG, "%s outdated/invalid (v%d != v%d); writing updated defaults",
                 GROUPS_JSON_PATH, file_ver, GROUPS_JSON_VERSION);
        storage_groups_write_spiffs(groups, true);
    }

    free(buf);
}
