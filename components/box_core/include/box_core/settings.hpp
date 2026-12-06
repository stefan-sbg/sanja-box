#pragma once

#include <cstdint>
#include <string>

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

// Connecting the Child's Spotify Account (ADR 0002).
struct SpotifySettings {
    // The relay page on GitHub Pages (pages/callback/). The Parent registers
    // exactly this URI in their Spotify developer app.
    std::string redirectUri = "https://stefan-sbg.github.io/sanja-box/callback/";
};

// When the box switches itself off.
struct PowerSettings {
    // Minutes without playback before the box powers off; 0 = never.
    std::uint16_t autoOffMinutes = 10;
};

// What a Parent configures about the box. Defaults for now; the Web App sets
// them later.
struct Settings {
    VolumeSettings volume;
    SpotifySettings spotify;
    PowerSettings power;
};

}  // namespace sanja
