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
        spotify_accounts.cpp
        web_server.cpp
        wifi.cpp
    INCLUDE_DIRS .
    REQUIRES
        box_core http_api minimp3 web_app
        esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_pcnt esp_driver_sdmmc esp_driver_spi
        esp_timer app_update esp_app_format fatfs sdmmc
        esp_wifi esp_netif esp_event esp_http_server esp_http_client nvs_flash mbedtls json lwip esp_adc
)

# The Web App (webapp/dist) is embedded in the app image by components/web_app.
