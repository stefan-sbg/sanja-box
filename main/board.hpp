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

// SD card over SDMMC slot 1 in 1-bit mode. The ESP32 routes slot 1 through
// fixed IOMUX pins (CLK 14, CMD 15, D0 2), so they are not configurable;
// D1..D3 (4, 12, 13) stay free for I2C and the Neopixel ring.
constexpr const char* kSdMountPoint = "/sd";

// I2S to the MAX98357A amplifier (no MCLK)
constexpr gpio_num_t kI2sDout = GPIO_NUM_25;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_27;
constexpr gpio_num_t kI2sLrc = GPIO_NUM_26;

// Rotary encoder (input only, no internal pulls; the encoder board pulls up)
constexpr gpio_num_t kEncoderClk = GPIO_NUM_34;
constexpr gpio_num_t kEncoderDt = GPIO_NUM_39;

// Battery voltage through a 300k/100k divider (V_adc = V_bat / 4)
constexpr gpio_num_t kBatteryVoltage = GPIO_NUM_35;  // ADC1 channel 7
constexpr int kBatteryDividerRatio = 4;

// Expander channels
constexpr int kChannelPrevButton = 100;       // low = pressed
constexpr int kChannelPlayPauseButton = 101;  // low = pressed
constexpr int kChannelNextButton = 102;       // low = pressed
constexpr int kChannelEncoderButton = 105;    // low = pressed; wakes the box
constexpr int kChannelHeadphoneDetect = 108;   // low = headphones plugged in
constexpr int kChannelSpeakerAmpEnable = 113;  // high = speaker amp on
constexpr int kChannelPeripheralPower = 114;   // low = peripherals (RC522, LEDs, SD, ...) on

}  // namespace board
