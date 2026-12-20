#include "power_switch.hpp"

#include <cstdint>

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_sleep.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board.hpp"

namespace {

constexpr const char* kTag = "power";
constexpr std::uint16_t kEncoderButton = 1u << (board::kChannelEncoderButton - 100);
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(20);
constexpr int kIntReleaseAttempts = 50;  // about 1 s

bool encoderPressed(PortExpander& expander) {
    std::uint16_t levels = 0xFFFF;
    if (expander.readInputs(levels) != ESP_OK) return false;
    return (levels & kEncoderButton) == 0;  // active low
}

}  // namespace

void PowerSwitch::powerOff() {
    ESP_LOGI(kTag, "powering off");
    // The core has saved the Position and told the Player to stop; give the
    // decoder task a moment to close the track.
    ledRing_.show(sanja::LedPattern::Off);
    ledRing_.render(0);
    vTaskDelay(pdMS_TO_TICKS(100));

    // Amp off, then the switched rail (RC522, LED ring, SD, ...) off.
    expander_.setOutput(board::kChannelSpeakerAmpEnable, false);
    expander_.setOutput(board::kChannelPeripheralPower, true);  // high = off
    vTaskDelay(pdMS_TO_TICKS(200));
    if (beforeSleep_) beforeSleep_();
    sleep(expander_);
}

void PowerSwitch::sleepAgainUnlessEncoderWoke(PortExpander& expander) {
    if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_EXT0) return;  // power-on or reset
    if (encoderPressed(expander)) {
        ESP_LOGI(kTag, "woken by the encoder");
        return;
    }
    // Another input changed (a button, the headphone jack), or the encoder
    // was released before this check: not a wake-up.
    ESP_LOGI(kTag, "woken by another input or a short press: sleeping again");
    sleep(expander);
}

void PowerSwitch::sleep(PortExpander& expander) {
    // The release of the press that powered off must not wake the box again.
    while (encoderPressed(expander)) vTaskDelay(kPollPeriod);

    // INT is held low until the inputs are read; read until it is released.
    gpio_set_direction(board::kExpanderInterrupt, GPIO_MODE_INPUT);
    for (int i = 0; i < kIntReleaseAttempts && gpio_get_level(board::kExpanderInterrupt) == 0; ++i) {
        std::uint16_t levels = 0;
        expander.readInputs(levels);
        vTaskDelay(kPollPeriod);
    }
    // If INT is still low (an input keeps changing), the box wakes at once,
    // finds the encoder released and sleeps again.

    esp_sleep_enable_ext0_wakeup(board::kExpanderInterrupt, 0);
    esp_deep_sleep_start();
}
