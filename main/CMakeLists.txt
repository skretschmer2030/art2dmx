# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Simon Kretschmer

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    if(CONFIG_ART2DMX_BOARD_GUITION_4848S040)
        set(BOARD_DIR "boards/guition_4848s040")
        set(BOARD_DISPLAY_SRC "${BOARD_DIR}/display_4848s040.c")
        set(UI_DIR "ui_480x480")
    else()
        message(FATAL_ERROR "No supported art2dmx board selected in Kconfig (CONFIG_ART2DMX_BOARD_*)")
    endif()

    file(GLOB_RECURSE UI_SRCS "${UI_DIR}/*.c")
endif()

idf_component_register(
    SRCS "main.c"
         "${BOARD_DISPLAY_SRC}"
         "storage_service.c"
         "storage_groups.c"
         "wifi_manager.c"
         "web_server.c"
         "artnet.c"
         "scene_manager.c"
         "dmx_engine.c"
         "status_indicator.c"
         "ui_actions.c"
         "ui_custom.c"
         ${UI_SRCS}
    INCLUDE_DIRS "." "${BOARD_DIR}" "${UI_DIR}"
    REQUIRES esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_i2c esp_driver_uart esp_psram esp_timer nvs_flash spiffs esp_wifi esp_netif esp_event esp_http_server
)
