// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Simon Kretschmer

#include "web_server.h"
#include "storage_service.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

static const char *TAG = "web_server";

/* ── Lightweight 4 KB ring buffer for debug log capture ─────────────────────── */

#define LOG_BUF_SIZE   4096
#define GROUPS_MAX_RX  4096

static char s_log_buf[LOG_BUF_SIZE];
static size_t s_log_head = 0;       // Next write index
static bool s_log_wrapped = false;  // True once the buffer has wrapped around
static portMUX_TYPE s_log_lock = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_orig_vprintf = NULL;

/**
 * @brief Append a formatted log message to the static ring buffer.
 *
 * Called from any core (including Core 0 real-time tasks), so it uses a fixed
 * stack buffer and a spinlock with zero heap allocation.
 */
static int log_capture_vprintf(const char *fmt, va_list args)
{
    char line[256];
    va_list copy;
    va_copy(copy, args);
    int len = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);

    if (len > 0) {
        size_t n = (size_t)len;
        if (n >= sizeof(line)) {
            n = sizeof(line) - 1;
        }

        portENTER_CRITICAL(&s_log_lock);
        for (size_t i = 0; i < n; i++) {
            s_log_buf[s_log_head++] = line[i];
            if (s_log_head >= LOG_BUF_SIZE) {
                s_log_head = 0;
                s_log_wrapped = true;
            }
        }
        portEXIT_CRITICAL(&s_log_lock);
    }

    // Forward to the original UART0 logger so serial output keeps working
    if (s_orig_vprintf) {
        return s_orig_vprintf(fmt, args);
    }
    return vprintf(fmt, args);
}

/* ── Embedded minimal HTML page ─────────────────────────────────────────────── */

static const char INDEX_HTML[] =
"<!DOCTYPE html><html><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>art2dmx</title>"
"<style>"
"body{font-family:sans-serif;max-width:900px;margin:20px auto;padding:0 12px;background:#121212;color:#eee}"
"h1,h2{margin:14px 0 8px}section{background:#1e1e1e;padding:12px;border-radius:6px;margin-bottom:16px}"
"pre{background:#111;padding:10px;border-radius:4px;overflow:auto;max-height:320px;font-size:12px;white-space:pre-wrap}"
"button,a.btn{display:inline-block;padding:6px 12px;margin:4px 4px 4px 0;background:#2b6cb0;color:#fff;border:0;border-radius:4px;text-decoration:none;cursor:pointer;font-size:14px}"
"#status{margin-left:8px;font-size:13px}"
"</style></head><body>"
"<h1>art2dmx</h1>"

"<section><h2>Fixture Groups</h2>"
"<div>"
"<a class='btn' href='/api/groups?download=1'>Download groups.json</a>"
"<input type='file' id='f' accept='.json,application/json'>"
"<button onclick='upload()'>Upload JSON</button>"
"<button onclick='loadGroups()'>Refresh</button>"
"<span id='status'></span>"
"</div>"
"<pre id='groups'>Loading...</pre></section>"

"<section><h2>Debug Messages</h2>"
"<div><button onclick='loadLogs()'>Refresh Logs</button></div>"
"<pre id='logs'>Loading...</pre></section>"

"<script>"
"async function loadGroups(){"
"const r=await fetch('/api/groups');"
"document.getElementById('groups').textContent=await r.text();"
"}"
"async function loadLogs(){"
"const r=await fetch('/api/logs');"
"const el=document.getElementById('logs');"
"el.textContent=await r.text();"
"el.scrollTop=el.scrollHeight;"
"}"
"async function upload(){"
"const fi=document.getElementById('f');"
"const st=document.getElementById('status');"
"if(!fi.files.length){st.textContent='Select a file first.';return;}"
"const txt=await fi.files[0].text();"
"const r=await fetch('/api/groups',{method:'POST',headers:{'Content-Type':'application/json'},body:txt});"
"st.textContent=await r.text();"
"if(r.ok)loadGroups();"
"}"
"loadGroups();loadLogs();"
"</script></body></html>";

/* ── HTTP handlers ──────────────────────────────────────────────────────────── */

static esp_err_t handle_index_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handle_groups_get(httpd_req_t *req)
{
    char *json = storage_export_groups_json();
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to export groups");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");

    // Offer browser download when ?download=1 is requested
    char query[32];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char val[8];
        if (httpd_query_key_value(query, "download", val, sizeof(val)) == ESP_OK && strcmp(val, "1") == 0) {
            httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"groups.json\"");
        }
    }

    esp_err_t err = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return err;
}

static esp_err_t handle_groups_post(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len >= GROUPS_MAX_RX) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body size (1..4095 bytes)");
        return ESP_FAIL;
    }

    char *buf = malloc((size_t)req->content_len + 1);
    if (!buf) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return ESP_FAIL;
    }

    int total = 0;
    while (total < req->content_len) {
        int r = httpd_req_recv(req, buf + total, req->content_len - total);
        if (r <= 0) {
            free(buf);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Incomplete request body");
            return ESP_FAIL;
        }
        total += r;
    }
    buf[total] = '\0';

    esp_err_t err = storage_import_groups_json(buf);
    free(buf);

    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid groups JSON");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "Groups updated and saved.");
}

static esp_err_t handle_logs_get(httpd_req_t *req)
{
    char *copy = malloc(LOG_BUF_SIZE + 1);
    if (!copy) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return ESP_FAIL;
    }

    size_t len = 0;
    portENTER_CRITICAL(&s_log_lock);
    if (s_log_wrapped) {
        size_t tail = LOG_BUF_SIZE - s_log_head;
        memcpy(copy, s_log_buf + s_log_head, tail);
        memcpy(copy + tail, s_log_buf, s_log_head);
        len = LOG_BUF_SIZE;
    } else {
        memcpy(copy, s_log_buf, s_log_head);
        len = s_log_head;
    }
    portEXIT_CRITICAL(&s_log_lock);
    copy[len] = '\0';

    httpd_resp_set_type(req, "text/plain");
    esp_err_t err = httpd_resp_send(req, copy, (ssize_t)len);
    free(copy);
    return err;
}

/* ── Public init ────────────────────────────────────────────────────────────── */

esp_err_t web_server_init(void)
{
    // Install log hook once before starting the server
    if (!s_orig_vprintf) {
        s_orig_vprintf = esp_log_set_vprintf(log_capture_vprintf);
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 1; // Keep HTTP handling off Core 0 real-time DMX/Art-Net

    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t routes[] = {
        { .uri = "/",           .method = HTTP_GET,  .handler = handle_index_get },
        { .uri = "/api/groups", .method = HTTP_GET,  .handler = handle_groups_get },
        { .uri = "/api/groups", .method = HTTP_POST, .handler = handle_groups_post },
        { .uri = "/api/logs",   .method = HTTP_GET,  .handler = handle_logs_get },
    };

    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(server, &routes[i]);
    }

    ESP_LOGI(TAG, "Web interface started on port %d", config.server_port);
    return ESP_OK;
}
