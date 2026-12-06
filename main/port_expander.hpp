#pragma once

#include <driver/i2c_master.h>
#include <esp_err.h>

// PCA9555 port expander: switches the peripheral power line and the speaker
// amp, and reads inputs such as headphone detection. Channels follow
// board.hpp (100..115).
class PortExpander {
public:
    esp_err_t init();
    esp_err_t setOutput(int channel, bool high);
    // Reads the level of an input channel. Safe to call from another task
    // than setOutput (the I2C driver serialises bus access).
    esp_err_t readInput(int channel, bool& high);

private:
    esp_err_t writeRegister(uint8_t reg, uint8_t value);

    i2c_master_bus_handle_t bus_ = nullptr;
    i2c_master_dev_handle_t device_ = nullptr;
    uint8_t output_[2] = {0xFF, 0xFF};    // PCA9555 power-on default
    uint8_t direction_[2] = {0xFF, 0xFF};  // 1 = input (power-on default)
};
