#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Configure UART_NUM_1 (GPIO 40 TX, GPIO 2 DE HIGH) and start TaskDmxOut on Core 0
 *        at 40 Hz (25 ms cycle). Must be called after scene_manager_init().
 */
esp_err_t dmx_engine_init(void);

/**
 * @brief Total DMX512 frames transmitted since boot.
 */
uint32_t dmx_engine_get_frame_count(void);

/**
 * @brief Returns true if TaskDmxOut is running.
 */
bool dmx_engine_is_running(void);

#ifdef __cplusplus
}
#endif
