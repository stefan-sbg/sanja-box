#pragma once

// ESPuino Complete pin map (see the spec, "Hardware adapters").
// Port expander channels follow ESPuino's numbering: 100..107 = port 0,
// 108..115 = port 1 of the PCA9555.

#include <driver/gpio.h>

namespace board {

// RC522 over SPI
constexpr gpio_num_t kRfidCs = GPIO_NUM_21;
constexpr gpio_num_t kRfidMosi = GPIO_NUM_23;
constexpr gpio_num_t kRfidMiso = GPIO_NUM_19;
constexpr gpio_num_t kRfidSck = GPIO_NUM_18;

// Neopixel ring (WS2812B, GRB)
constexpr gpio_num_t kNeopixel = GPIO_NUM_12;

// PCA9555 port expander on I2C
constexpr gpio_num_t kI2cSda = GPIO_NUM_13;
constexpr gpio_num_t kI2cScl = GPIO_NUM_4;
constexpr gpio_num_t kExpanderInterrupt = GPIO_NUM_36;
constexpr uint8_t kExpanderAddress = 0x20;

// Expander channels
constexpr int kChannelSpeakerAmpEnable = 113;  // high = speaker amp on
constexpr int kChannelPeripheralPower = 114;   // low = peripherals (RC522, LEDs, SD, ...) on

}  // namespace board
