#pragma once

#include <cstdint>
#include <optional>

#include "box_core/ports.hpp"

namespace sanja {

// LED Presenter: turns the box state into the pattern on the ring. A base
// pattern reflects the steady state; a transient overlay (boot animation,
// Card flash) is shown on top of it until it expires.
class LedPresenter {
public:
    explicit LedPresenter(LedPort& led) : led_(led) {}

    void setBase(LedPattern pattern);
    void setProgress(std::uint16_t perMille);
    void overlay(LedPattern pattern, std::uint32_t nowMs, std::uint32_t durationMs);
    void tick(std::uint32_t nowMs);
    // Shows the volume (out of maxVolume) as an overlay.
    void overlayVolume(std::uint8_t volume, std::uint8_t maxVolume, std::uint32_t nowMs, std::uint32_t durationMs);

    // Shows the battery level (per cent) as an overlay.
    void overlayBattery(std::uint8_t percent, std::uint32_t nowMs, std::uint32_t durationMs);
    // Darkens the ring for good: the box powers off.
    void off();

private:
    struct Overlay {
        LedPattern pattern;
        std::uint32_t endsAtMs;
    };

    void present();

    LedPort& led_;
    LedPattern base_ = LedPattern::Off;
    std::optional<Overlay> overlay_;
    std::optional<LedPattern> shown_;
    std::optional<std::uint16_t> progress_;
};

}  // namespace sanja
