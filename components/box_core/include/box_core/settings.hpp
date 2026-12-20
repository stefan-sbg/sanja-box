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

// The LED ring.
struct LedSettings {
    // Brightness in per cent of the ring's maximum brightness (menuconfig),
    // 1..100.
    std::uint8_t brightnessPercent = 100;
};

// Playback.
struct PlaybackSettings {
    // Removing the Card pauses its Content; false: it plays on until the
    // Play/Pause button, another Card or its end.
    bool pauseOnCardRemoved = true;
};

// What a Parent configures about the box in the Web App ("Einstellungen").
// The Box Core validates changes, keeps them in Storage and applies them at
// once.
struct Settings {
    VolumeSettings volume;
    SpotifySettings spotify;
    PowerSettings power;
    LedSettings led;
    PlaybackSettings playback;
};

// Outcome of changing the Settings.
enum class UpdateSettingsOutcome {
    Ok,
    Invalid,  // a value is out of range, or the start volume exceeds a limit
};

}  // namespace sanja
