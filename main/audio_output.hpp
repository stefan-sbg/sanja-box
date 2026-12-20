#pragma once

#include <cstdint>

#include "audio_player.hpp"
#include "box_core/ports.hpp"
#include "port_expander.hpp"

// The Box Core's audio output: the volume scales the decoded PCM in the
// AudioPlayer (the MAX98357A has no volume control), the speaker is switched
// through the amp enable line on the port expander. The headphone board
// (MS6324) has no enable pin and always plays.
class AudioOut : public sanja::AudioOutput {
public:
    AudioOut(AudioPlayer& player, PortExpander& expander) : player_(player), expander_(expander) {}

    void setVolume(std::uint8_t volume) override;
    void setSpeakerOn(bool on) override;

private:
    AudioPlayer& player_;
    PortExpander& expander_;
};
