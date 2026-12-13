#include "control_mapping.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kOpenAccessPointHoldMs = 5'000;
constexpr std::uint32_t kResetParentAccountsHoldMs = 10'000;

constexpr std::uint8_t bitOf(Button button) { return static_cast<std::uint8_t>(1u << static_cast<int>(button)); }
constexpr std::uint8_t kPrevAndNext = bitOf(Button::Prev) | bitOf(Button::Next);
constexpr std::uint8_t kAllButtons = kPrevAndNext | bitOf(Button::PlayPause);
}  // namespace

bool ControlMapping::pressed(Button button, std::uint32_t nowMs) {
    const bool alone = held_ == 0;
    held_ |= bitOf(button);
    heldChanged(nowMs);
    return alone;
}

void ControlMapping::released(Button button, std::uint32_t nowMs) {
    if ((held_ & bitOf(button)) == 0) return;  // held since boot, never reported as pressed
    held_ &= static_cast<std::uint8_t>(~bitOf(button));
    heldChanged(nowMs);
}

ControlMapping::Gesture ControlMapping::tick(std::uint32_t nowMs) {
    if (gestureDone_) return Gesture::None;
    const std::uint32_t heldMs = nowMs - heldSinceMs_;  // unsigned: survives the counter wrapping
    if (held_ == kPrevAndNext && heldMs >= kOpenAccessPointHoldMs) {
        gestureDone_ = true;
        return Gesture::OpenAccessPoint;
    }
    if (held_ == kAllButtons && heldMs >= kResetParentAccountsHoldMs) {
        gestureDone_ = true;
        return Gesture::ResetParentAccounts;
    }
    return Gesture::None;
}

void ControlMapping::heldChanged(std::uint32_t nowMs) {
    heldSinceMs_ = nowMs;
    gestureDone_ = false;
}

}  // namespace sanja
