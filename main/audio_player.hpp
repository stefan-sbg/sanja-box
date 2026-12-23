#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

#include <driver/i2s_std.h>
#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <minimp3.h>

#include "box_core/events.hpp"
#include "box_core/ports.hpp"

// Plays MP3 files from the SD card over I2S to the MAX98357A.
// The Box Core's commands are queued to a decoder task pinned to core 1,
// which reads, decodes (minimp3) and writes PCM to I2S. When a track ends
// (or cannot be read) it posts TrackEnded with the track's playId; while a
// track plays it posts TrackProgress about twice a second. A track can start
// at an offset (a Card's Position). stop() waits until the decoder task has
// closed the file, so the Box Core can delete it right after; what I2S holds
// by then (up to 93 ms) is still heard, see silence().
// It is also the one output stage for Spotify: the Spotify Connect receiver
// (cspot, or the sound from the Spotify Bridge) writes its PCM through
// writePcm(), so the volume applies the same way.
class AudioPlayer : public sanja::Player {
public:
    using EventSink = void (*)(const sanja::Event& event);

    esp_err_t start(EventSink sink);

    void play(const std::string& trackPath, std::uint32_t playId, std::uint32_t offsetMs) override;
    void pause() override;
    void resume() override;
    void stop() override;

    // Volume level 0..sanja::kMaxVolume; applies from the next decoded frame.
    // May be called from any task.
    void setVolume(std::uint8_t volume);

    // Plays PCM from another source (Spotify): interleaved 16-bit stereo at
    // hz, scaled in place by the volume. Blocks until I2S has taken it.
    // Only while no SD track plays; may be called from any task.
    void writePcm(std::int16_t* pcm, std::size_t frames, int hz);

    // Whether an SD track plays (not paused): the output is taken.
    bool isPlayingTrack() const { return playingTrack_.load(std::memory_order_relaxed); }
    // How many of the sample frames given to I2S have not been heard yet, up
    // to about 93 ms.
    std::size_t framesInOutput() const;
    // Silences what I2S still holds, at once instead of after 93 ms. Call
    // it while nobody writes. Returns framesInOutput() of that moment.
    std::size_t silence();

private:
    static constexpr std::size_t kDmaBuffers = 8;
    static constexpr std::size_t kDmaBufferFrames = 512;
    static constexpr std::size_t kMaxPathLength = 256;

    struct Command {
        enum class Type : std::uint8_t { Play, Pause, Resume, Stop } type;
        std::uint32_t playId;
        std::uint32_t offsetMs;
        char path[kMaxPathLength];
    };

    void send(const Command& command);
    static void taskEntry(void* arg);
    void run();
    void apply(const Command& command);
    void openTrack(const char* path, std::uint32_t playId, std::uint32_t offsetMs);
    // Moves the file to about offsetMs into the audio that starts at
    // audioStart; the input buffer holds the audio's first bytes.
    void seek(long audioStart, std::uint32_t offsetMs);
    void restartInputAt(long filePosition);
    void closeTrack();
    // Decodes one frame and writes it to I2S; false when the track is over.
    bool decodeFrame();
    // Scales by the volume and writes to I2S at hz. Needs output_.
    void output(std::int16_t* pcm, std::size_t frames, int hz);
    void refill();
    void setSampleRate(int hz);
    void write(const std::int16_t* pcm, std::size_t frames);
    static bool onDmaBufferSent(i2s_chan_handle_t channel, i2s_event_data_t* event, void* arg);
    void trackEnded();
    void countFrame(std::size_t frameBytes, std::size_t frames, int hz);

    EventSink sink_ = nullptr;
    QueueHandle_t commands_ = nullptr;
    SemaphoreHandle_t stopped_ = nullptr;  // given once a Stop command closed the file
    i2s_chan_handle_t tx_ = nullptr;
    int sampleRate_ = 44100;
    std::atomic<std::int32_t> gainQ15_{0};  // PCM scale factor, 32768 = 1.0
    std::atomic<bool> playingTrack_{false};
    std::mutex output_;  // the I2S channel, its sample rate and written_

    // What the DMA holds. The interrupt handler counts the buffers played.
    std::size_t written_ = 0;  // sample frames since the channel was enabled
    std::atomic<void*> dmaBuffers_[kDmaBuffers] = {};
    std::atomic<std::uint32_t> framesInDma_{0};
    std::atomic<std::uint32_t> bufferSentUs_{0};  // when the DMA went on to its current buffer
    std::atomic<bool> dmaWasIdle_{true};  // the buffer being played was not written by us

    // Decoder task state
    mp3dec_t* decoder_ = nullptr;
    std::uint8_t* input_ = nullptr;  // compressed bytes read from the file
    std::size_t inputFilled_ = 0;
    std::int16_t* pcm_ = nullptr;
    FILE* file_ = nullptr;
    bool endOfFile_ = false;
    bool paused_ = false;
    std::uint32_t playId_ = 0;
    int discardFrames_ = 0;  // after a seek, until the bit reservoir refills

    // Progress of the current track
    std::size_t audioBytes_ = 0;     // file size without the ID3v2 tag
    std::size_t consumedBytes_ = 0;  // MP3 bytes decoded so far (or skipped by a seek)
    std::uint64_t playedFrames_ = 0;  // PCM frames (per channel) so far, from the track's start
    std::uint32_t reportedMs_ = 0;   // elapsed time last posted
};
