// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "esp_err.h"

/**
 * @brief Install the log-capture hook and start the HTTP web server on Core 1.
 *
 * Serves a minimal UI on port 80 with:
 * - Current fixture groups viewer + JSON download/upload (/api/groups)
 * - Live debug log viewer (/api/logs)
 *
 * @return ESP_OK on success, or an esp_err_t error code.
 */
esp_err_t web_server_init(void);

#endif // WEB_SERVER_H
