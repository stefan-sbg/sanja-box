idf_component_register(
    SRCS
        main.cpp
        audio_output.cpp
        audio_player.cpp
        battery_gauge.cpp
        buttons.cpp
        captive_dns.cpp
        card_reader.cpp
        crypto.cpp
        encoder.cpp
        headphone_jack.cpp
        led_ring.cpp
        nvs_storage.cpp
        port_expander.cpp
        power_switch.cpp
        sd_card.cpp
        spotify_accounts.cpp
        web_server.cpp
        wifi.cpp
    INCLUDE_DIRS .
    REQUIRES
        box_core http_api minimp3
        esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_pcnt esp_driver_sdmmc esp_driver_spi
        esp_timer app_update fatfs sdmmc
        esp_wifi esp_netif esp_event esp_http_server esp_http_client nvs_flash mbedtls json lwip esp_adc
)

# The Web App (webapp/, built and gzipped into webapp/dist) becomes the
# LittleFS image that `idf.py flash` writes next to the firmware.
set(WEBAPP_DIST ${CMAKE_CURRENT_LIST_DIR}/../webapp/dist)
if(NOT EXISTS ${WEBAPP_DIST}/index.html.gz)
    message(FATAL_ERROR
        "The Web App is not built (${WEBAPP_DIST}/index.html.gz is missing). "
        "Run scripts/build-webapp.sh first; scripts/build-firmware.sh does this for you.")
endif()
littlefs_create_partition_image(littlefs ${WEBAPP_DIST} FLASH_IN_PROJECT)
