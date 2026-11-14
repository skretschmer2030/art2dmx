file(GLOB_RECURSE UI_SRCS "ui/*.c")

idf_component_register(SRCS "main.c" "display.c" "storage_service.c" "storage_groups.c" "wifi_manager.c" "web_server.c" "artnet.c" "scene_manager.c" "dmx_engine.c" "status_indicator.c" "ui_actions.c" "ui_custom.c" ${UI_SRCS}
                       INCLUDE_DIRS "." "ui"
                       REQUIRES esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_i2c esp_driver_uart esp_psram esp_timer nvs_flash spiffs esp_wifi esp_netif esp_event esp_http_server)
