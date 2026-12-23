#include "bridge_sound.hpp"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

namespace {

constexpr const char* kTag = "bridge_sound";
// 2 s to bridge gaps in the Wi-Fi, and what is on its way meanwhile: about
// 93 ms in the output (kept until heard), as much until the bridge is told of
// new room, and the rest for the way there and back.
constexpr std::size_t kBufferFrames = sanja::SoundStream::kSampleRate * 9 / 4;
constexpr TickType_t kIdleWait = pdMS_TO_TICKS(200);
constexpr TickType_t kPlayingWait = pdMS_TO_TICKS(10);  // the output holds 93 ms

std::uint32_t nowMs() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

}  // namespace

esp_err_t BridgeSound::start(HeardListener onHeard, AwayListener onAway, std::function<void()> onFrames) {
    onHeard_ = std::move(onHeard);
    onAway_ = std::move(onAway);
    onFrames_ = std::move(onFrames);
    auto* memory = static_cast<std::uint8_t*>(
        heap_caps_malloc(kBufferFrames * sanja::SoundStream::kFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (memory == nullptr) return ESP_ERR_NO_MEM;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stream_.emplace(memory, kBufferFrames);
    }
    // As the SD player's: core 1, away from Wi-Fi, lwIP and the link's task.
    return xTaskCreatePinnedToCore(&BridgeSound::taskEntry, "bridge_sound", 4096, this, 5, &task_, 1) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

void BridgeSound::play(const std::string& request) {
    stop();
    silenceOutput();  // also of an SD track before it: from here on the stream counts what the output holds
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_) return;
        const std::uint32_t number = stream_->start(request, nowMs());
        ESP_LOGI(kTag, "stream %lu", static_cast<unsigned long>(number));
    }
    changed();
}

bool BridgeSound::skip(const std::string& to) {
    bool wasPlaying;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_) return false;
        wasPlaying = stream_->isPlaying();
        if (!stream_->skip(to, nowMs())) return false;
        paused_ = false;
    }
    // The new stream cannot have reached the output yet: the bridge has not
    // even been asked for it.
    if (wasPlaying) silenceOutput();
    changed();
    return true;
}

void BridgeSound::pause() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_ || !stream_->pause(nowMs())) return;
        // The task takes nothing more, so output_ is free soon.
        paused_ = true;
    }
    std::lock_guard<std::mutex> output(output_);
    // While an SD track plays, the output holds nothing of the stream.
    const std::size_t dropped = audio_.isPlayingTrack() ? 0 : audio_.silence();
    std::lock_guard<std::mutex> lock(mutex_);
    stream_->silenced(dropped);
    changed();
}

void BridgeSound::resume() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_ || !paused_) return;
        stream_->resume();
        paused_ = false;
    }
    changed();
}

void BridgeSound::stop() {
    bool wasPlaying;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_) return;
        wasPlaying = stream_->isPlaying();
        stream_->stop(nowMs());
        paused_ = false;
    }
    if (wasPlaying) silenceOutput();
    changed();
}

void BridgeSound::silenceOutput() {
    std::lock_guard<std::mutex> output(output_);
    if (!audio_.isPlayingTrack()) audio_.silence();
}

bool BridgeSound::isPaused() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return paused_;
}

bool BridgeSound::canResume() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stream_ && stream_->canResume();
}

void BridgeSound::expectSound() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stream_) stream_->expectSound(nowMs());
}

std::optional<sanja::SoundTrack> BridgeSound::heardTrack() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stream_ ? stream_->heardTrack() : std::nullopt;
}

void BridgeSound::linkOpened() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stream_) stream_->linkOpened();
}

void BridgeSound::linkClosed() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stream_) stream_->linkClosed();
}

bool BridgeSound::sound(std::uint32_t stream, const std::uint8_t* data, std::size_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    return !stream_ || stream_->sound(stream, data, size);
}

bool BridgeSound::marker(std::uint32_t stream, const sanja::SoundMarker& marker) {
    std::lock_guard<std::mutex> lock(mutex_);
    return !stream_ || stream_->marker(stream, marker);
}

void BridgeSound::lost(std::uint32_t stream, bool takenOver) {
    bool silenced;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_) return;
        const bool wasPlaying = stream_->isPlaying();
        stream_->lost(stream, takenOver);
        silenced = wasPlaying && !stream_->isPlaying();
    }
    if (!takenOver) return;
    if (silenced) silenceOutput();
    if (task_ != nullptr) xTaskNotifyGive(task_);  // to tell it
}

std::vector<sanja::LinkFrame> BridgeSound::takeFrames() {
    const std::uint32_t now = nowMs();
    if (signalDbm_ == 0 || now - signalAtMs_ >= 1000) {  // not with every packet
        signalDbm_ = wifi_.signalDbm();
        signalAtMs_ = now;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return stream_ ? stream_->takeFrames(now, signalDbm_) : std::vector<sanja::LinkFrame>{};
}

// Wakes the playback task and the link's.
void BridgeSound::changed() {
    if (task_ != nullptr) xTaskNotifyGive(task_);
    if (onFrames_) onFrames_();
}

void BridgeSound::taskEntry(void* arg) { static_cast<BridgeSound*>(arg)->run(); }

void BridgeSound::run() {
    std::uint32_t blocks = 0;
    for (;;) {
        const bool played = playBlock();
        // Room in the buffer: about when the stream makes a credit of it.
        if (played && ++blocks % 8 == 0 && onFrames_) onFrames_();

        bool playing, away;
        std::vector<sanja::SoundMarker> reached;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            playing = stream_->isPlaying();
            away = stream_->soundStaysAway(nowMs());
            while (const auto marker = stream_->nextHeard()) reached.push_back(*marker);
            if (const auto track = stream_->nextProgress()) reached.push_back(sanja::SoundMarker{false, *track});
        }
        for (const sanja::SoundMarker& marker : reached) {
            if (onHeard_) onHeard_(marker);
        }
        if (away) {
            ESP_LOGW(kTag, "the sound stays away");
            if (onAway_) onAway_();
        }
        if (playing == powerSaving_) {
            powerSaving_ = !playing;
            wifi_.setPowerSaving(powerSaving_);
        }
        if (!played) ulTaskNotifyTake(pdTRUE, playing ? kPlayingWait : kIdleWait);
    }
}

bool BridgeSound::playBlock() {
    if (audio_.isPlayingTrack()) return false;
    std::lock_guard<std::mutex> output(output_);
    std::size_t frames;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        frames = stream_->read(block_, kBlockFrames, audio_.framesInOutput(), nowMs());
    }
    if (frames == 0) return false;
    audio_.writePcm(block_, frames, sanja::SoundStream::kSampleRate);
    return true;
}
