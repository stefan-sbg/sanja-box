#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "audio_player.hpp"
#include "bridge_link/sound_stream.hpp"
#include "wifi.hpp"

// Plays the sound of the Spotify Bridge: the SoundStream
// (components/bridge_link) with its buffer in PSRAM, a task that moves the
// sound to the AudioPlayer's output, and Wi-Fi power saving, which is off
// only while a stream plays. An SD track has the output for itself: the sound
// waits while one plays. May be used from any task.
class BridgeSound : public sanja::SoundReceiver {
public:
    // Something was heard: a Track change, another half second of the Track,
    // or the end; or the Context was taken over. Called on the playback task without any lock.
    using HeardListener = std::function<void(const sanja::SoundMarker& marker)>;
    // The sound stays away (SoundStream::soundStaysAway()). Called likewise,
    // after what was heard before it.
    using AwayListener = std::function<void()>;

    BridgeSound(AudioPlayer& audio, Wifi& wifi) : audio_(audio), wifi_(wifi) {}

    // onFrames: there may be something to send to the bridge, see
    // takeFrames(); must return at once.
    esp_err_t start(HeardListener onHeard, AwayListener onAway, std::function<void()> onFrames);

    // Commands. They return within about 25 ms, and what was heard before is
    // silent then.
    // Asks the bridge for a new stream with this control message.
    void play(const std::string& request);
    // Goes on elsewhere in the Context: "next", "previous" or "restart", see
    // SoundStream::skip().
    bool skip(const std::string& to);
    void pause();
    void resume();
    void stop();
    bool isPaused() const;
    bool canResume() const;
    // The start was accepted: from now on the stream should be heard.
    void expectSound();
    // The Track being heard and how far, or where a skip goes; nothing while
    // that is unknown.
    std::optional<sanja::SoundTrack> heardTrack() const;

    // For the BridgeClient, which moves the frames.
    void linkOpened();
    void linkClosed();
    bool sound(std::uint32_t stream, const std::uint8_t* data, std::size_t size) override;
    bool marker(std::uint32_t stream, const sanja::SoundMarker& marker) override;
    void lost(std::uint32_t stream, bool takenOver) override;
    std::vector<sanja::LinkFrame> takeFrames();

private:
    static constexpr std::size_t kBlockFrames = 512;  // as the DMA buffers

    static void taskEntry(void* arg);
    void run();
    // Moves one block to the output; false if there is nothing to play now.
    bool playBlock();
    // What the output still holds, once the stream gives it nothing more.
    void silenceOutput();
    void changed();

    AudioPlayer& audio_;
    Wifi& wifi_;
    HeardListener onHeard_;
    AwayListener onAway_;
    std::function<void()> onFrames_;
    TaskHandle_t task_ = nullptr;
    bool powerSaving_ = true;  // playback task only
    int signalDbm_ = 0;        // these two: link's task only
    std::uint32_t signalAtMs_ = 0;

    // Held from taking a block out of the stream until the output has it, so
    // that nobody silences the output in between. Before mutex_.
    std::mutex output_;
    std::int16_t block_[kBlockFrames * 2];
    // Guards the stream; held only briefly.
    mutable std::mutex mutex_;
    std::optional<sanja::SoundStream> stream_;  // from start() on
    bool paused_ = false;
};
