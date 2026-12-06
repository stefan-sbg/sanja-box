#pragma once

// Fake for the AudioOutput port, shared by the host tests.

#include <cstdint>
#include <optional>

#include "box_core/ports.hpp"

namespace sanja {

// Remembers the last volume and speaker state the core set; empty until set.
class FakeAudioOutput : public AudioOutput {
public:
    void setVolume(std::uint8_t level) override { volume = level; }
    void setSpeakerOn(bool on) override { speakerOn = on; }

    std::optional<std::uint8_t> volume;
    std::optional<bool> speakerOn;
};

}  // namespace sanja
