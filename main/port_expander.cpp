#include "port_expander.hpp"

#include <esp_check.h>

#include "board.hpp"

namespace {
constexpr uint8_t kRegInput0 = 0x00;
constexpr uint8_t kRegOutput0 = 0x02;
constexpr uint8_t kRegConfig0 = 0x06;
constexpr int kTimeoutMs = 50;
}  // namespace

esp_err_t PortExpander::init() {
    i2c_master_bus_config_t busConfig = {};
    busConfig.i2c_port = I2C_NUM_0;
    busConfig.sda_io_num = board::kI2cSda;
    busConfig.scl_io_num = board::kI2cScl;
    busConfig.clk_source = I2C_CLK_SRC_DEFAULT;
    busConfig.glitch_ignore_cnt = 7;
    busConfig.flags.enable_internal_pullup = true;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&busConfig, &bus_), "expander", "i2c bus");

    i2c_device_config_t deviceConfig = {};
    deviceConfig.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    deviceConfig.device_address = board::kExpanderAddress;
    deviceConfig.scl_speed_hz = 400000;
    return i2c_master_bus_add_device(bus_, &deviceConfig, &device_);
}

esp_err_t PortExpander::setOutput(int channel, bool high) {
    const int port = (channel - 100) / 8;
    const uint8_t bit = 1u << ((channel - 100) % 8);
    if (high) {
        output_[port] |= bit;
    } else {
        output_[port] &= ~bit;
    }
    direction_[port] &= ~bit;
    // Set the level before switching the channel to output to avoid a glitch.
    ESP_RETURN_ON_ERROR(writeRegister(kRegOutput0 + port, output_[port]), "expander", "output");
    return writeRegister(kRegConfig0 + port, direction_[port]);
}

esp_err_t PortExpander::readInput(int channel, bool& high) {
    const int port = (channel - 100) / 8;
    const uint8_t reg = kRegInput0 + port;
    uint8_t value = 0;
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(device_, &reg, 1, &value, 1, kTimeoutMs), "expander", "input");
    high = (value & (1u << ((channel - 100) % 8))) != 0;
    return ESP_OK;
}

esp_err_t PortExpander::writeRegister(uint8_t reg, uint8_t value) {
    const uint8_t data[2] = {reg, value};
    return i2c_master_transmit(device_, data, sizeof(data), kTimeoutMs);
}
