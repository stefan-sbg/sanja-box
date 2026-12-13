#pragma once

#include <cstdint>

#include "box_core/events.hpp"

namespace sanja {

// Control Mapping: which buttons are held together, and for how long. Turns
// held combinations into the Parents' gestures:
// - Prev + Next held for 5 s opens the setup access point;
// - Prev + Play-Pause + Next held for 10 s resets the Parent Accounts.
// A press while another button is held belongs to a combination and does
// not control playback; the first button of a combination still does.
class ControlMapping {
public:
    enum class Gesture { None, OpenAccessPoint, ResetParentAccounts };

    // Whether the press controls playback.
    bool pressed(Button button, std::uint32_t nowMs);
    void released(Button button, std::uint32_t nowMs);
    // The gesture that completed by now, once per hold.
    Gesture tick(std::uint32_t nowMs);

private:
    void heldChanged(std::uint32_t nowMs);

    std::uint8_t held_ = 0;  // bit per Button
    std::uint32_t heldSinceMs_ = 0;
    bool gestureDone_ = false;
};

}  // namespace sanja
