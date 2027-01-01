// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"
#include "storage_service.h"

#ifdef __cplusplus
extern "C" {
#endif

ESP_EVENT_DECLARE_BASE(SCENE_EVENTS);

typedef enum {
    SCENE_EVENT_STATE_CHANGED = 0,  // source_mode / active_slots_mask / blackout changed
    SCENE_EVENT_SAVED,              // payload: uint8_t slot_index (0..STORAGE_MAX_SCENES-1)
} scene_event_id_t;

typedef enum {
    SCENE_SOURCE_STANDALONE = 0,
    SCENE_SOURCE_LIVE_SACN,
} scene_source_mode_t;

typedef struct {
    scene_source_mode_t source_mode;
    bool                blackout;
    uint16_t            active_slots_mask;  // bit i = 1 if slot i (0..STORAGE_MAX_SCENES-1) is active
    bool                is_fading;
} scene_manager_state_t;

/**
 * @brief Initialize scene_manager state, register ARTNET_EVENTS handler, and load fallback scene.
 *        Must be called after storage_service_init() and artnet_init().
 */
esp_err_t scene_manager_init(void);

/**
 * @brief Recall a stored preset slot (0..STORAGE_MAX_SCENES-1) and start a masked crossfade.
 */
esp_err_t scene_manager_recall(uint8_t slot_index);

/**
 * @brief Freeze the current live sACN frame (or standalone output if offline) into staging RAM
 *        when the user opens the Store Scene modal.
 */
esp_err_t scene_manager_capture_staging(void);

/**
 * @brief Save the frozen staging snapshot to slot_index with the given name, group bitmask
 *        (bit 0=MH, 1=Spots, 2=Front, 3=Back, 4=Effect, 0xFF=All), and UI tile color.
 *        If group_selection_bits == 0 on an existing (non-empty) slot, only name and
 *        color_hex are updated and the existing DMX values and channel mask are preserved.
 */
esp_err_t scene_manager_save_staged(uint8_t slot_index,
                                    const char *name,
                                    uint8_t group_selection_bits,
                                    uint32_t color_hex);

/**
 * @brief Delete/clear a preset slot back to empty/uninitialized state and deactivate it if active.
 */
esp_err_t scene_manager_delete_slot(uint8_t slot_index);

/**
 * @brief Enable or disable non-destructive Blackout (forces all 512 channels to 0).
 */
void scene_manager_set_blackout(bool enabled);

/**
 * @brief Toggle between SCENE_SOURCE_LIVE_SACN (pass-through) and SCENE_SOURCE_STANDALONE
 *        (forced local sending). If sACN is currently offline, remains in SCENE_SOURCE_STANDALONE.
 */
void scene_manager_toggle_source_mode(void);

/**
 * @brief Thread-safe getter for current scene_manager state.
 */
void scene_manager_get_state(scene_manager_state_t *out_state);

/**
 * @brief Compose the active 512-byte DMX output frame (called at 40 Hz by TaskDmxOut on Core 0).
 *        Zero heap allocation.
 */
void scene_manager_render_frame(uint8_t out_dmx_512[DMX_UNIVERSE_SIZE]);

#ifdef __cplusplus
}
#endif
