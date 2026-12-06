#pragma once

#include <cstdint>
#include <variant>

#include "box_core/card.hpp"

namespace sanja {

// Inputs to the Box Core. Adapters turn hardware and player happenings into
// these events. Every event type stays trivially copyable so that the
// firmware can pass events through a FreeRTOS queue to the core task.

// The box has started (power-on or wake from deep sleep).
struct Booted {};

// The reader detected a Card on the box.
struct CardPlaced {
    CardUid uid;
};

// The Card was taken off the box.
struct CardRemoved {};

// Periodic tick so the core can run its timers (LED flashes, idle timer, ...).
struct TimeTick {};

// The Player finished the track it was told to play with this playId.
struct TrackEnded {
    std::uint32_t playId;
};

// The encoder was turned by this many detents; positive = clockwise = louder.
struct EncoderTurned {
    std::int16_t detents;
};

// Headphones were plugged in or pulled out.
struct HeadphonesPlugged {};
struct HeadphonesUnplugged {};

using Event = std::variant<Booted, CardPlaced, CardRemoved, TimeTick, TrackEnded, EncoderTurned, HeadphonesPlugged,
                           HeadphonesUnplugged>;

}  // namespace sanja
