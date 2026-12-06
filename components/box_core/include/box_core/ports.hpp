#pragma once

#include <cstdint>

namespace sanja {

// Outputs of the Box Core. Hardware adapters implement these; host tests use
// fakes. Ports describe *what* the box shows or does, never *how*.

// What the LED ring should show. The LED adapter renders each pattern
// (including its animation) until it is told to show another one.
enum class LedPattern {
    Off,
    Boot,         // boot animation after power-on
    Idle,         // nothing to report
    KnownCard,    // short green flash: the box knows the placed Card
    UnknownCard,  // short red flash: the box does not know the placed Card
};

class LedPort {
public:
    virtual ~LedPort() = default;
    // Called only when the pattern changes.
    virtual void show(LedPattern pattern) = 0;
};

// Monotonic milliseconds since boot.
class Clock {
public:
    virtual ~Clock() = default;
    virtual std::uint32_t nowMs() const = 0;
};

}  // namespace sanja
