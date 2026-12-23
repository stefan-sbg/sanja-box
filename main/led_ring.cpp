#include "led_ring.hpp"

#include <esp_check.h>
#include <sdkconfig.h>

#include "board.hpp"

using sanja::LedPattern;

namespace {
constexpr std::uint32_t kLedCount = CONFIG_SANJA_LED_COUNT;
constexpr std::uint32_t kMaxBrightness = CONFIG_SANJA_LED_MAX_BRIGHTNESS;
constexpr std::uint32_t kBootRevolutionMs = 750;
constexpr std::uint32_t kBootTailLength = 6;
constexpr std::uint32_t kLowBatteryBlinkMs = 250;  // on, then off as long
constexpr std::uint32_t kBreathMs = 2400;  // dim, bright, dim again
// Idle: a faint dot with a short tail, one slow revolution, so the box is
// visibly on without playing.
constexpr std::uint32_t kIdleRevolutionMs = 4000;
constexpr std::uint32_t kIdleTailLength = 3;
constexpr std::uint32_t kIdleLevel = 60;  // of 255, before the brightness scaling
}  // namespace

// A colour channel (0..255 at full brightness) at the ring's maximum
// brightness and the brightness a Parent set. A lit channel stays lit.
std::uint8_t LedRing::scale(std::uint32_t value) const {
    const std::uint32_t scaled = value * kMaxBrightness * brightnessPercent_ / (255 * 100);
    return static_cast<std::uint8_t>(value > 0 && scaled == 0 ? 1 : scaled);
}

esp_err_t LedRing::init() {
    led_strip_config_t stripConfig = {};
    stripConfig.strip_gpio_num = board::kNeopixel;
    stripConfig.max_leds = kLedCount;
    stripConfig.led_model = LED_MODEL_WS2812;
    stripConfig.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;

    led_strip_rmt_config_t rmtConfig = {};
    rmtConfig.clk_src = RMT_CLK_SRC_DEFAULT;
    rmtConfig.resolution_hz = 10 * 1000 * 1000;

    ESP_RETURN_ON_ERROR(led_strip_new_rmt_device(&stripConfig, &rmtConfig, &strip_), "led_ring", "rmt device");
    return led_strip_clear(strip_);
}

void LedRing::show(LedPattern pattern) {
    pattern_ = pattern;
    patternStarted_ = false;
    dirty_ = true;
}

void LedRing::setProgress(std::uint16_t perMille) {
    progressPerMille_ = perMille;
    if (pattern_ == LedPattern::Progress) dirty_ = true;
}

void LedRing::setVolumeLevel(std::uint8_t volume, std::uint8_t maxVolume) {
    volume_ = volume;
    maxVolume_ = maxVolume;
    if (pattern_ == LedPattern::Volume) dirty_ = true;
}

void LedRing::setBatteryLevel(std::uint8_t percent) {
    batteryPercent_ = percent;
    if (pattern_ == LedPattern::Battery) dirty_ = true;
}

void LedRing::setBrightness(std::uint8_t percent) {
    brightnessPercent_ = percent;
    dirty_ = true;
}

void LedRing::render(std::uint32_t nowMs) {
    if (strip_ == nullptr) return;
    if (!patternStarted_) {
        patternStartMs_ = nowMs;
        patternStarted_ = true;
    }

    switch (pattern_) {
        case LedPattern::Boot:
            drawBootFrame(nowMs - patternStartMs_);
            led_strip_refresh(strip_);
            return;
        case LedPattern::BatteryLow:
            drawLowBatteryFrame(nowMs - patternStartMs_);
            led_strip_refresh(strip_);
            return;
        case LedPattern::TakenOver:
            drawBreathFrame(nowMs - patternStartMs_, 160, 0, 255);
            led_strip_refresh(strip_);
            return;
        case LedPattern::Waiting:
            drawBreathFrame(nowMs - patternStartMs_, 0, 255, 0);
            led_strip_refresh(strip_);
            return;
        case LedPattern::Idle:
            drawIdleFrame(nowMs - patternStartMs_);
            led_strip_refresh(strip_);
            return;
        case LedPattern::Battery:
            if (dirty_) drawBattery();
            break;
        case LedPattern::KnownCard:
            if (dirty_) fill(0, 255, 0);
            break;
        case LedPattern::UnknownCard:
        case LedPattern::CannotPlay:
            if (dirty_) fill(255, 0, 0);
            break;
        case LedPattern::Acknowledge:
            if (dirty_) fill(255, 255, 255);
            break;
        case LedPattern::Progress:
            if (dirty_) drawProgress();
            break;
        case LedPattern::Volume:
            if (dirty_) drawVolume();
            break;
        case LedPattern::Off:
            if (dirty_) led_strip_clear(strip_);
            dirty_ = false;
            return;
    }
    if (dirty_) led_strip_refresh(strip_);
    dirty_ = false;
}

void LedRing::fill(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    for (std::uint32_t i = 0; i < kLedCount; ++i) {
        led_strip_set_pixel(strip_, i, scale(r), scale(g), scale(b));
    }
}

// A warm white comet running around the ring.
void LedRing::drawBootFrame(std::uint32_t elapsedMs) {
    const std::uint32_t head = (elapsedMs % kBootRevolutionMs) * kLedCount / kBootRevolutionMs;
    for (std::uint32_t i = 0; i < kLedCount; ++i) {
        const std::uint32_t behind = (head + kLedCount - i) % kLedCount;
        const std::uint32_t level = behind < kBootTailLength ? 255 * (kBootTailLength - behind) / kBootTailLength : 0;
        led_strip_set_pixel(strip_, i, scale(level), scale(level * 180 / 255), scale(level * 100 / 255));
    }
}

// The ring fills clockwise from LED 0 in a calm blue; the LED at the edge of
// the fill is dimmed in proportion, so the ring grows smoothly.
void LedRing::drawProgress() {
    const std::uint32_t litScaled = std::uint32_t{progressPerMille_} * kLedCount * 255 / 1000;
    for (std::uint32_t i = 0; i < kLedCount; ++i) {
        const std::uint32_t start = i * 255;
        const std::uint32_t level = litScaled >= start + 255 ? 255 : (litScaled > start ? litScaled - start : 0);
        led_strip_set_pixel(strip_, i, 0, scale(level * 60 / 255), scale(level));
    }
}

// A bar around the ring: all LEDs lit = the active limit. Any volume above
// silence lights at least one LED.
void LedRing::drawVolume() {
    std::uint32_t lit = maxVolume_ == 0 ? 0 : (volume_ * kLedCount + maxVolume_ - 1) / maxVolume_;
    if (lit > kLedCount) lit = kLedCount;
    for (std::uint32_t i = 0; i < kLedCount; ++i) {
        if (i < lit) {
            led_strip_set_pixel(strip_, i, scale(40), scale(120), scale(255));
        } else {
            led_strip_set_pixel(strip_, i, 0, 0, 0);
        }
    }
}

// A bar around the ring as long as the charge left: green when well
// charged, yellow below half, red below a fifth. Any charge lights one LED.
void LedRing::drawBattery() {
    std::uint32_t lit = (std::uint32_t{batteryPercent_} * kLedCount + 99) / 100;
    if (lit > kLedCount) lit = kLedCount;
    std::uint8_t r = 0, g = 255;
    if (batteryPercent_ < 20) {
        r = 255;
        g = 0;
    } else if (batteryPercent_ < 50) {
        r = 255;
        g = 180;
    }
    for (std::uint32_t i = 0; i < kLedCount; ++i) {
        if (i < lit) {
            led_strip_set_pixel(strip_, i, scale(r), scale(g), 0);
        } else {
            led_strip_set_pixel(strip_, i, 0, 0, 0);
        }
    }
}

// The whole ring blinks orange.
void LedRing::drawLowBatteryFrame(std::uint32_t elapsedMs) {
    const bool on = (elapsedMs / kLowBatteryBlinkMs) % 2 == 0;
    fill(on ? 255 : 0, on ? 100 : 0, 0);
}

// A faint warm white dot running slowly around the ring: the box is on.
void LedRing::drawIdleFrame(std::uint32_t elapsedMs) {
    const std::uint32_t head = (elapsedMs % kIdleRevolutionMs) * kLedCount / kIdleRevolutionMs;
    for (std::uint32_t i = 0; i < kLedCount; ++i) {
        const std::uint32_t behind = (head + kLedCount - i) % kLedCount;
        const std::uint32_t level = behind < kIdleTailLength ? kIdleLevel * (kIdleTailLength - behind) / kIdleTailLength : 0;
        led_strip_set_pixel(strip_, i, scale(level), scale(level * 180 / 255), scale(level * 100 / 255));
    }
}

// The whole ring breathes slowly in a colour: purple while another device has
// taken the Spotify Context over, green while a Card waits for Spotify.
void LedRing::drawBreathFrame(std::uint32_t elapsedMs, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const std::uint32_t phase = elapsedMs % kBreathMs;
    const std::uint32_t half = kBreathMs / 2;
    const std::uint32_t rising = phase < half ? phase : kBreathMs - phase;
    const std::uint32_t level = 40 + 215 * rising / half;
    fill(level * r / 255, level * g / 255, level * b / 255);
}
