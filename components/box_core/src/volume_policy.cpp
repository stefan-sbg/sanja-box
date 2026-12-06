#include "volume_policy.hpp"

#include <algorithm>

namespace sanja {

VolumePolicy::VolumePolicy(AudioOutput& audio, const VolumeSettings& settings)
    : audio_(audio), settings_(settings), volume_(settings.startVolume) {}

void VolumePolicy::boot() {
    volume_ = std::min(settings_.startVolume, limit());
    audio_.setSpeakerOn(!headphones_);
    audio_.setVolume(volume_);
}

void VolumePolicy::turn(int steps) {
    volume_ = static_cast<std::uint8_t>(std::clamp(volume_ + steps, 0, int{limit()}));
    audio_.setVolume(volume_);
}

void VolumePolicy::setHeadphones(bool plugged) {
    headphones_ = plugged;
    audio_.setSpeakerOn(!headphones_);
    volume_ = std::min(volume_, limit());
    audio_.setVolume(volume_);
}

void VolumePolicy::update(const VolumeSettings& settings) {
    settings_ = settings;
    volume_ = std::min(volume_, limit());
    audio_.setVolume(volume_);
}

std::uint8_t VolumePolicy::limit() const {
    return std::min(headphones_ ? settings_.headphoneMaxVolume : settings_.speakerMaxVolume, kMaxVolume);
}

}  // namespace sanja
