#include "led_presenter.hpp"

namespace sanja {

void LedPresenter::setBase(LedPattern pattern) {
    base_ = pattern;
    present();
}

void LedPresenter::setProgress(std::uint16_t perMille) {
    if (progress_ != perMille) {
        progress_ = perMille;
        led_.setProgress(perMille);
    }
}

void LedPresenter::overlay(LedPattern pattern, std::uint32_t nowMs, std::uint32_t durationMs) {
    overlay_ = Overlay{pattern, nowMs + durationMs};
    present();
}

void LedPresenter::overlayVolume(std::uint8_t volume, std::uint8_t maxVolume, std::uint32_t nowMs,
                                 std::uint32_t durationMs) {
    led_.setVolumeLevel(volume, maxVolume);
    overlay(LedPattern::Volume, nowMs, durationMs);
}

void LedPresenter::overlayBattery(std::uint8_t percent, std::uint32_t nowMs, std::uint32_t durationMs) {
    led_.setBatteryLevel(percent);
    overlay(LedPattern::Battery, nowMs, durationMs);
}

void LedPresenter::off() {
    overlay_.reset();
    setBase(LedPattern::Off);
}

void LedPresenter::tick(std::uint32_t nowMs) {
    // Signed difference keeps working when the millisecond counter wraps.
    if (overlay_ && static_cast<std::int32_t>(nowMs - overlay_->endsAtMs) >= 0) {
        overlay_.reset();
    }
    present();
}

void LedPresenter::present() {
    const LedPattern wanted = overlay_ ? overlay_->pattern : base_;
    if (shown_ != wanted) {
        shown_ = wanted;
        led_.show(wanted);
    }
}

}  // namespace sanja
