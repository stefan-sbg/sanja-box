idf_component_register(
    SRCS
        main.cpp
        card_reader.cpp
        led_ring.cpp
        port_expander.cpp
    INCLUDE_DIRS .
    REQUIRES box_core esp_driver_gpio esp_driver_i2c esp_driver_spi esp_timer app_update
)
