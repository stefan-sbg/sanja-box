#include "settings_rules.hpp"

namespace sanja {

namespace {
constexpr std::uint16_t kMaxAutoOffMinutes = 240;
}  // namespace

bool isValid(const Settings& settings) {
    const VolumeSettings& volume = settings.volume;
    const bool limitsValid = volume.speakerMaxVolume >= 1 && volume.speakerMaxVolume <= kMaxVolume &&
                             volume.headphoneMaxVolume >= 1 && volume.headphoneMaxVolume <= kMaxVolume;
    const bool startValid = volume.startVolume >= 1 && volume.startVolume <= volume.speakerMaxVolume &&
                            volume.startVolume <= volume.headphoneMaxVolume;
    const bool brightnessValid = settings.led.brightnessPercent >= 1 && settings.led.brightnessPercent <= 100;
    const bool autoOffValid = settings.power.autoOffMinutes <= kMaxAutoOffMinutes;
    return limitsValid && startValid && brightnessValid && autoOffValid;
}

Settings withParentSettings(Settings base, const Settings& parent) {
    base.volume = parent.volume;
    base.power = parent.power;
    base.led = parent.led;
    base.playback = parent.playback;
    return base;
}

bool operator==(const Settings& a, const Settings& b) {
    return a.volume.startVolume == b.volume.startVolume && a.volume.speakerMaxVolume == b.volume.speakerMaxVolume &&
           a.volume.headphoneMaxVolume == b.volume.headphoneMaxVolume &&
           a.power.autoOffMinutes == b.power.autoOffMinutes && a.led.brightnessPercent == b.led.brightnessPercent &&
           a.playback.pauseOnCardRemoved == b.playback.pauseOnCardRemoved;
}

}  // namespace sanja
