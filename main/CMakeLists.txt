idf_component_register(
    SRCS
        main.cpp
        audio_output.cpp
        audio_player.cpp
        battery_gauge.cpp
        buttons.cpp
        card_reader.cpp
        encoder.cpp
        headphone_jack.cpp
        led_ring.cpp
        nvs_storage.cpp
        port_expander.cpp
        power_switch.cpp
        sd_card.cpp
    INCLUDE_DIRS .
    REQUIRES box_core minimp3 esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_pcnt esp_driver_sdmmc esp_driver_spi
             esp_timer app_update fatfs sdmmc nvs_flash esp_adc
)
