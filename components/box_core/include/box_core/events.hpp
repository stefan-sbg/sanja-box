#pragma once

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

// The Wi-Fi adapter joined one of the saved networks.
struct NetworkConnected {};

// The Wi-Fi adapter could not join any saved network (none in range, wrong
// password, ...). It keeps trying in the background.
struct NetworkConnectFailed {};

// The connection to the joined network was lost.
struct NetworkDisconnected {};

using Event = std::variant<Booted, CardPlaced, CardRemoved, TimeTick, NetworkConnected, NetworkConnectFailed,
                           NetworkDisconnected>;

}  // namespace sanja
