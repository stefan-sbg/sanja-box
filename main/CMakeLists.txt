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
        spotify_receiver.cpp
        spotify_web_api.cpp
        web_server.cpp
        wifi.cpp
    INCLUDE_DIRS .
    REQUIRES
        box_core http_api minimp3
        esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_pcnt esp_driver_sdmmc esp_driver_spi
        esp_timer app_update fatfs sdmmc
        esp_wifi esp_netif esp_event esp_http_server esp_http_client nvs_flash mbedtls json lwip esp_adc
)

# cspot, the Spotify Connect receiver (third_party/cspot, a git submodule;
# GPL-3.0, which makes the firmware GPL-3.0). Only what cspot needs from
# bell: no codecs but its Vorbis decoder (tremor), no audio sinks (the box
# owns I2S), no MQTT, no web server (ZeroConf runs on ours), cJSON only.
set(BELL_DISABLE_CODECS ON CACHE BOOL "" FORCE)
set(BELL_DISABLE_SINKS ON CACHE BOOL "" FORCE)
set(BELL_DISABLE_MQTT ON CACHE BOOL "" FORCE)
set(BELL_DISABLE_WEBSERVER ON CACHE BOOL "" FORCE)
set(BELL_ONLY_CJSON ON CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(CSPOT_DIR ${CMAKE_CURRENT_LIST_DIR}/../third_party/cspot/cspot)
if(NOT EXISTS ${CSPOT_DIR}/CMakeLists.txt OR NOT EXISTS ${CSPOT_DIR}/bell/CMakeLists.txt)
    message(FATAL_ERROR "cspot is missing: run `git submodule update --init --recursive`.")
endif()
add_subdirectory(${CSPOT_DIR} ${CMAKE_CURRENT_BINARY_DIR}/cspot)
target_link_libraries(${COMPONENT_LIB} PRIVATE cspot)

# The Web App (webapp/, built and gzipped into webapp/dist) becomes the
# LittleFS image that `idf.py flash` writes next to the firmware.
set(WEBAPP_DIST ${CMAKE_CURRENT_LIST_DIR}/../webapp/dist)
if(NOT EXISTS ${WEBAPP_DIST}/index.html.gz)
    message(FATAL_ERROR
        "The Web App is not built (${WEBAPP_DIST}/index.html.gz is missing). "
        "Run scripts/build-webapp.sh first; scripts/build-firmware.sh does this for you.")
endif()
littlefs_create_partition_image(littlefs ${WEBAPP_DIST} FLASH_IN_PROJECT)
