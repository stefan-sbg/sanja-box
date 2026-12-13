#include "audio_output.hpp"

#include <esp_log.h>

#include "board.hpp"

void AudioOut::setVolume(std::uint8_t volume) { player_.setVolume(volume); }

void AudioOut::setSpeakerOn(bool on) {
    if (expander_.setOutput(board::kChannelSpeakerAmpEnable, on) != ESP_OK) {
        ESP_LOGE("audio_output", "cannot switch the speaker %s", on ? "on" : "off");
    }
}
