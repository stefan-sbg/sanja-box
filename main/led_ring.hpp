#pragma once

#include <cstdint>

#include <esp_err.h>
#include <led_strip.h>

#include "box_core/ports.hpp"

// Renders the Box Core's LED patterns on the Neopixel ring. show() only
// records the pattern; render() draws the current frame and is called
// periodically from the core task.
class LedRing : public sanja::LedPort {
public:
    esp_err_t init();
    void show(sanja::LedPattern pattern) override;
    void setProgress(std::uint16_t perMille) override;
    void setVolumeLevel(std::uint8_t volume, std::uint8_t maxVolume) override;
    void setBatteryLevel(std::uint8_t percent) override;
    void setBrightness(std::uint8_t percent) override;
    void render(std::uint32_t nowMs);

private:
    std::uint8_t scale(std::uint32_t value) const;
    void fill(std::uint8_t r, std::uint8_t g, std::uint8_t b);
    void drawBootFrame(std::uint32_t elapsedMs);
    void drawProgress();
    void drawVolume();
    void drawBattery();
    void drawLowBatteryFrame(std::uint32_t elapsedMs);
    void drawBreathFrame(std::uint32_t elapsedMs, std::uint8_t r, std::uint8_t g, std::uint8_t b);
    void drawIdleFrame(std::uint32_t elapsedMs);

    led_strip_handle_t strip_ = nullptr;
    sanja::LedPattern pattern_ = sanja::LedPattern::Off;
    std::uint32_t patternStartMs_ = 0;
    bool patternStarted_ = false;
    bool dirty_ = true;
    std::uint16_t progressPerMille_ = 0;
    std::uint8_t volume_ = 0;
    std::uint8_t maxVolume_ = 1;
    std::uint8_t batteryPercent_ = 0;
    std::uint8_t brightnessPercent_ = 100;  // of CONFIG_SANJA_LED_MAX_BRIGHTNESS
};
