#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

#include "battery_monitor.hpp"
#include "box_core/keep_awake.hpp"
#include "led_presenter.hpp"

namespace sanja {

// Power Policy: when the box switches itself off and what the ring shows of
// the battery. The box powers off when the encoder is held for two seconds,
// when the battery is critical, and after the idle time (a setting) without
// being in use. A tap on the encoder shows the battery level; a low battery
// blinks the ring orange once a minute.
class PowerPolicy {
public:
    explicit PowerPolicy(LedPresenter& ledPresenter) : ledPresenter_(ledPresenter) {}

    void booted(std::uint32_t nowMs) { usedAtMs_ = nowMs; }
    // The Child or a Parent used the box: the idle time starts again.
    void used(std::uint32_t nowMs) { usedAtMs_ = nowMs; }
    // Holds off auto-off while the returned object lives.
    KeepAwake keepAwake() { return KeepAwake(keepAwakeHolds_); }

    void encoderPressed(std::uint32_t nowMs) { encoderPressedAtMs_ = nowMs; }
    // A tap shows the battery level.
    void encoderReleased(std::uint32_t nowMs);
    // False: the battery is critical, power off now.
    bool batteryMeasured(std::uint16_t millivolts, std::uint32_t nowMs);
    // True: power off now. inUse: the box plays or a Parent works with it.
    bool tick(std::uint32_t nowMs, bool inUse, std::uint16_t autoOffMinutes);

    // The battery's charge, 0..100; nothing before the first measurement.
    std::optional<std::uint8_t> batteryPercent() const { return battery_.percent(); }

private:
    void blinkIfBatteryLow(std::uint32_t nowMs);

    LedPresenter& ledPresenter_;
    BatteryMonitor battery_;
    std::uint32_t usedAtMs_ = 0;  // when the box was last in use
    // Parent work outside the core that keeps the box awake (uploads).
    std::shared_ptr<std::atomic<int>> keepAwakeHolds_ = std::make_shared<std::atomic<int>>(0);
    std::optional<std::uint32_t> encoderPressedAtMs_;   // while the encoder button is held
    std::optional<std::uint32_t> lowBatteryBlinkAtMs_;  // next orange blink while the battery is low
};

}  // namespace sanja
