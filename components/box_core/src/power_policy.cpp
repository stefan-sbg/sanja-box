#include "power_policy.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kLongPressMs = 2000;         // holding the encoder this long powers off
constexpr std::uint32_t kBatteryShownMs = 3000;      // after a tap on the encoder
constexpr std::uint32_t kLowBatteryBlinkMs = 3000;   // the ring blinks orange this long ...
constexpr std::uint32_t kLowBatteryEveryMs = 60000;  // ... once a minute while the battery is low
constexpr std::uint32_t kMinuteMs = 60 * 1000;
}  // namespace

void PowerPolicy::encoderReleased(std::uint32_t nowMs) {
    if (!encoderPressedAtMs_) return;  // held since boot: the press that woke the box
    encoderPressedAtMs_.reset();
    if (const auto percent = battery_.percent()) ledPresenter_.overlayBattery(*percent, nowMs, kBatteryShownMs);
}

bool PowerPolicy::batteryMeasured(std::uint16_t millivolts, std::uint32_t nowMs) {
    battery_.measured(millivolts);
    switch (battery_.charge()) {
        case BatteryMonitor::Charge::Critical: return false;
        case BatteryMonitor::Charge::Low:
            if (!lowBatteryBlinkAtMs_) lowBatteryBlinkAtMs_ = nowMs;
            break;
        case BatteryMonitor::Charge::Ok: lowBatteryBlinkAtMs_.reset(); break;
    }
    blinkIfBatteryLow(nowMs);
    return true;
}

bool PowerPolicy::tick(std::uint32_t nowMs, bool inUse, std::uint16_t autoOffMinutes) {
    blinkIfBatteryLow(nowMs);
    if (encoderPressedAtMs_ && nowMs - *encoderPressedAtMs_ >= kLongPressMs) return true;
    if (inUse || *keepAwakeHolds_ > 0) {
        usedAtMs_ = nowMs;
        return false;
    }
    return autoOffMinutes != 0 && nowMs - usedAtMs_ >= std::uint32_t{autoOffMinutes} * kMinuteMs;
}

void PowerPolicy::blinkIfBatteryLow(std::uint32_t nowMs) {
    if (!lowBatteryBlinkAtMs_ || static_cast<std::int32_t>(nowMs - *lowBatteryBlinkAtMs_) < 0) return;
    ledPresenter_.overlay(LedPattern::BatteryLow, nowMs, kLowBatteryBlinkMs);
    *lowBatteryBlinkAtMs_ = nowMs + kLowBatteryEveryMs;
}

}  // namespace sanja
