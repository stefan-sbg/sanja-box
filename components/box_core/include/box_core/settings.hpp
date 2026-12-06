#pragma once

#include <cstdint>

namespace sanja {

// The volume scale shared by the core and the audio output: 0 is silent,
// kMaxVolume is full scale. The audio output maps a level to its gain.
constexpr std::uint8_t kMaxVolume = 30;

// Volume Policy settings: limits and start volume, on the 0..kMaxVolume scale.
struct VolumeSettings {
    std::uint8_t startVolume = 12;         // after boot
    std::uint8_t speakerMaxVolume = 24;    // limit while the speaker plays
    std::uint8_t headphoneMaxVolume = 16;  // limit while headphones are plugged in
};

// What a Parent configures about the box. Defaults for now; the Web App sets
// them later.
struct Settings {
    VolumeSettings volume;
};

}  // namespace sanja
