#pragma once

#include <cstdint>

#include "box_core/ports.hpp"
#include "box_core/settings.hpp"

namespace sanja {

// Volume Policy: keeps the volume within the active limit (speaker or
// headphones), starts at the start volume and switches the speaker off while
// headphones are plugged in.
class VolumePolicy {
public:
    VolumePolicy(AudioOutput& audio, const VolumeSettings& settings);

    // Tells the audio output the volume and speaker state after boot.
    void boot();
    // Changes the volume by this many steps.
    void turn(int steps);
    // Headphones plugged in (speaker off, headphone limit) or pulled out.
    void setHeadphones(bool plugged);

private:
    std::uint8_t limit() const;

    AudioOutput& audio_;
    VolumeSettings settings_;
    std::uint8_t volume_;
    bool headphones_ = false;
};

}  // namespace sanja
