# The Spotify adapters only with CONFIG_SANJA_SPOTIFY (off by default,
# docs/adr/0004), and of the receivers only the chosen one: cspot or the
# Spotify Bridge (docs/adr/0005; bridge_receiver.hpp has no source file yet).
# bridge_link compiles in every variant; only the bridge's links it in.
set(spotify_srcs)
if(CONFIG_SANJA_SPOTIFY)
    list(APPEND spotify_srcs spotify_accounts.cpp spotify_web_api.cpp)
endif()
if(CONFIG_SANJA_SPOTIFY_CSPOT)
    list(APPEND spotify_srcs cspot_receiver.cpp)
endif()
if(CONFIG_SANJA_SPOTIFY_BRIDGE)
    list(APPEND spotify_srcs bridge_client.cpp bridge_sound.cpp)
endif()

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
        ota.cpp
        port_expander.cpp
        power_switch.cpp
        sd_card.cpp
        web_server.cpp
        wifi.cpp
        ${spotify_srcs}
    INCLUDE_DIRS .
    REQUIRES
        box_core bridge_link http_api minimp3 web_app
        esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_pcnt esp_driver_sdmmc esp_driver_spi
        esp_timer app_update esp_app_format fatfs sdmmc
        esp_wifi esp_netif esp_event esp_http_server esp_http_client nvs_flash mbedtls json lwip esp_adc vfs
)

# card_reader.cpp sets the RC522 up again after a reset of the chip, which
# only the library's internal header offers.
idf_component_get_property(rc522_dir abobija__rc522 COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE ${rc522_dir}/internal)

if(CONFIG_SANJA_SPOTIFY_CSPOT)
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
endif()

# The Web App (webapp/dist) is embedded in the app image by components/web_app.
