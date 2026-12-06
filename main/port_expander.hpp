#pragma once

#include <driver/i2c_master.h>
#include <esp_err.h>

// PCA9555 port expander: switches the peripheral power line and the speaker
// amp, and reads the buttons and headphone detection.
class PortExpander {
public:
    esp_err_t init();
    esp_err_t setOutput(int channel, bool high);
    // Levels of all 16 channels, bit n = channel 100 + n. Reading also
    // releases the expander's INT line.
    esp_err_t readInputs(uint16_t& levels);

private:
    esp_err_t writeRegister(uint8_t reg, uint8_t value);

    i2c_master_bus_handle_t bus_ = nullptr;
    i2c_master_dev_handle_t device_ = nullptr;
    uint8_t output_[2] = {0xFF, 0xFF};    // PCA9555 power-on default
    uint8_t direction_[2] = {0xFF, 0xFF};  // 1 = input (power-on default)
};
