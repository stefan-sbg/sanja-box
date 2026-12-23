#include "audio_player.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <esp_check.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include "board.hpp"
#include "box_core/settings.hpp"

namespace {

constexpr const char* kTag = "audio_player";
constexpr std::size_t kInputSize = 16 * 1024;  // several MP3 frames
constexpr std::size_t kRefillBelow = 4 * 1024;  // > the largest MP3 frame (~2.9 KB)
constexpr UBaseType_t kCommandQueueLength = 4;
// minimp3 keeps ~16 KB of scratch on the stack per decoded frame.
constexpr std::uint32_t kTaskStackBytes = 32 * 1024;
constexpr UBaseType_t kTaskPriority = 5;
constexpr BaseType_t kTaskCore = 1;
// The volume scale spans this many decibels from level 1 to full scale, so
// each step sounds about equally louder.
constexpr float kVolumeRangeDb = 30.0f;
// Often enough that a Card placed again after a power cycle continues
// within about a second of where it was removed.
constexpr std::uint32_t kProgressEveryMs = 500;

long fileSize(FILE* file) {
    if (std::fseek(file, 0, SEEK_END) != 0) return 0;
    const long size = std::ftell(file);
    return size > 0 ? size : 0;
}

// Size of an ID3v2 tag at the start of the file (0 if there is none), so the
// decoder does not have to scan through embedded cover art.
std::size_t id3v2Size(const std::uint8_t* header, std::size_t length) {
    if (length < 10 || std::memcmp(header, "ID3", 3) != 0) return 0;
    const std::size_t size = (std::size_t(header[6] & 0x7F) << 21) | (std::size_t(header[7] & 0x7F) << 14) |
                             (std::size_t(header[8] & 0x7F) << 7) | std::size_t(header[9] & 0x7F);
    const bool hasFooter = (header[5] & 0x10) != 0;
    return 10 + size + (hasFooter ? 10 : 0);
}

}  // namespace

esp_err_t AudioPlayer::start(EventSink sink) {
    sink_ = sink;

    i2s_chan_config_t channelConfig = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channelConfig.auto_clear = true;  // silence instead of a buzz when no PCM comes (pause)
    channelConfig.dma_desc_num = kDmaBuffers;
    channelConfig.dma_frame_num = kDmaBufferFrames;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channelConfig, &tx_, nullptr), kTag, "i2s channel");

    i2s_std_config_t stdConfig = {};
    stdConfig.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100);
    stdConfig.clk_cfg.clk_src = I2S_CLK_SRC_APLL;  // exact 44.1 kHz on the ESP32
    stdConfig.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    stdConfig.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    stdConfig.gpio_cfg.bclk = board::kI2sBclk;
    stdConfig.gpio_cfg.ws = board::kI2sLrc;
    stdConfig.gpio_cfg.dout = board::kI2sDout;
    stdConfig.gpio_cfg.din = I2S_GPIO_UNUSED;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx_, &stdConfig), kTag, "i2s std mode");
    i2s_event_callbacks_t callbacks = {};
    callbacks.on_sent = &AudioPlayer::onDmaBufferSent;
    ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(tx_, &callbacks, this), kTag, "i2s callback");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx_), kTag, "i2s enable");

    decoder_ = static_cast<mp3dec_t*>(heap_caps_malloc(sizeof(mp3dec_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    pcm_ = static_cast<std::int16_t*>(heap_caps_malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(std::int16_t),
                                                       MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    input_ = static_cast<std::uint8_t*>(heap_caps_malloc(kInputSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    commands_ = xQueueCreate(kCommandQueueLength, sizeof(Command));
    stopped_ = xSemaphoreCreateBinary();
    if (decoder_ == nullptr || pcm_ == nullptr || input_ == nullptr || commands_ == nullptr || stopped_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreatePinnedToCore(&AudioPlayer::taskEntry, "audio_player", kTaskStackBytes, this, kTaskPriority,
                                nullptr, kTaskCore) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void AudioPlayer::play(const std::string& trackPath, std::uint32_t playId, std::uint32_t offsetMs) {
    Command command{Command::Type::Play, playId, offsetMs, {}};
    const int length = std::snprintf(command.path, sizeof(command.path), "%s%s", board::kSdMountPoint,
                                     trackPath.c_str());
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(command.path)) {
        ESP_LOGE(kTag, "path too long: %s", trackPath.c_str());
        command.path[0] = '\0';  // the task reports the track as ended
    }
    send(command);
}

void AudioPlayer::pause() { send(Command{Command::Type::Pause, 0, 0, {}}); }
void AudioPlayer::resume() { send(Command{Command::Type::Resume, 0, 0, {}}); }
void AudioPlayer::stop() {
    if (stopped_ == nullptr) return;  // not started
    xSemaphoreTake(stopped_, 0);       // forget a late signal of an earlier stop
    send(Command{Command::Type::Stop, 0, 0, {}});
    // The decoder task takes commands at least once per frame (~26 ms).
    if (xSemaphoreTake(stopped_, pdMS_TO_TICKS(500)) != pdTRUE) {
        ESP_LOGE(kTag, "stop not confirmed in time");
    }
}

void AudioPlayer::setVolume(std::uint8_t volume) {
    std::int32_t gain = 0;
    if (volume >= sanja::kMaxVolume) {
        gain = 32768;
    } else if (volume > 0) {
        const float db = kVolumeRangeDb * (static_cast<float>(volume) / sanja::kMaxVolume - 1.0f);
        gain = static_cast<std::int32_t>(32768.0f * std::pow(10.0f, db / 20.0f));
    }
    gainQ15_.store(gain, std::memory_order_relaxed);
}

void AudioPlayer::send(const Command& command) {
    // The decoder task drains the queue at least once per frame (~26 ms).
    if (xQueueSend(commands_, &command, pdMS_TO_TICKS(200)) != pdTRUE) {
        ESP_LOGE(kTag, "command queue full, dropping command");
    }
}

void AudioPlayer::taskEntry(void* arg) { static_cast<AudioPlayer*>(arg)->run(); }

void AudioPlayer::run() {
    Command command;
    for (;;) {
        const bool playing = file_ != nullptr && !paused_;
        // While playing, only peek at the queue; otherwise sleep until told.
        if (xQueueReceive(commands_, &command, playing ? 0 : portMAX_DELAY) == pdTRUE) {
            apply(command);
            continue;
        }
        if (!decodeFrame()) trackEnded();
    }
}

void AudioPlayer::apply(const Command& command) {
    switch (command.type) {
        case Command::Type::Play:
            openTrack(command.path, command.playId, command.offsetMs);
            break;
        case Command::Type::Pause:
            paused_ = true;
            playingTrack_ = false;
            break;
        case Command::Type::Resume:
            paused_ = false;
            playingTrack_ = file_ != nullptr;
            break;
        case Command::Type::Stop:
            closeTrack();
            // What I2S holds plays out: the Box Core also stops after the last
            // track was decoded, whose end is still to be heard.
            xSemaphoreGive(stopped_);
            break;
    }
}

void AudioPlayer::openTrack(const char* path, std::uint32_t playId, std::uint32_t offsetMs) {
    closeTrack();
    playId_ = playId;
    paused_ = false;
    discardFrames_ = 0;
    consumedBytes_ = 0;
    playedFrames_ = 0;
    reportedMs_ = 0;
    file_ = path[0] == '\0' ? nullptr : std::fopen(path, "rb");
    if (file_ == nullptr) {
        ESP_LOGE(kTag, "cannot open %s", path);
        trackEnded();
        return;
    }
    playingTrack_ = true;
    ESP_LOGI(kTag, "playing %s at %lu ms", path, static_cast<unsigned long>(offsetMs));
    const long size = fileSize(file_);
    restartInputAt(0);
    const std::size_t skip = id3v2Size(input_, inputFilled_);
    if (skip > 0) restartInputAt(static_cast<long>(skip));
    audioBytes_ = size > static_cast<long>(skip) ? static_cast<std::size_t>(size) - skip : 0;
    if (offsetMs > 0) seek(static_cast<long>(skip), offsetMs);
}

void AudioPlayer::restartInputAt(long filePosition) {
    std::fseek(file_, filePosition, SEEK_SET);
    mp3dec_init(decoder_);
    inputFilled_ = 0;
    endOfFile_ = false;
    refill();
}

// Seeks without reading the whole file (minimp3_ex would index every frame,
// which takes many seconds for an audiobook on 1-bit SD):
// - VBR files with a Xing header: interpolate in its table of contents.
// - Otherwise (CBR, also with an "Info" header): bytes = ms * kbps / 8.
// Accuracy: CBR to a frame (~26 ms); VBR to the TOC's resolution.
void AudioPlayer::seek(long audioStart, std::uint32_t offsetMs) {
    mp3dec_frame_info_t info;
    const int frameSamples = mp3dec_decode_frame(decoder_, input_, static_cast<int>(inputFilled_), nullptr, &info);
    if (info.frame_bytes == 0 || frameSamples == 0 || info.hz <= 0) {
        ESP_LOGW(kTag, "no MP3 frame found, playing from the beginning");
        restartInputAt(audioStart);
        return;
    }
    const std::uint8_t* frame = input_ + info.frame_offset;
    const long firstFrame = audioStart + info.frame_offset;

    const long size = fileSize(file_);

    // The Xing/Info tag follows the side information of the first frame.
    const bool mpeg1 = (frame[1] & 0x08) != 0;
    const bool mono = (frame[3] & 0xC0) == 0xC0;
    const std::size_t sideInfo = mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17);
    const std::uint8_t* tag = frame + 4 + sideInfo;
    const auto be32 = [](const std::uint8_t* p) {
        return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
    };
    const bool tagFits = static_cast<std::size_t>(info.frame_offset) + 4 + sideInfo + 120 <= inputFilled_;
    const bool isXing = tagFits && std::memcmp(tag, "Xing", 4) == 0;
    const bool isInfo = tagFits && std::memcmp(tag, "Info", 4) == 0;

    long target = 0;
    if (isXing || isInfo) {
        // The tag frame itself is silent; the audio starts after it.
        const long audioBegin = audioStart + info.frame_bytes;
        const std::uint32_t flags = be32(tag + 4);
        const std::uint8_t* field = tag + 8;
        std::uint32_t frames = 0;
        std::uint32_t bytes = 0;
        if (flags & 0x1) frames = be32(field), field += 4;
        if (flags & 0x2) bytes = be32(field), field += 4;
        const std::uint8_t* toc = (flags & 0x4) ? field : nullptr;
        const long audioBytes = bytes > 0 ? static_cast<long>(bytes) : size - audioBegin;
        const double durationMs = frames > 0 ? double(frames) * frameSamples * 1000.0 / info.hz : 0.0;
        if (isXing && toc != nullptr && durationMs > 0) {
            if (offsetMs >= durationMs) {
                target = size;
            } else {
                const double percent = offsetMs * 100.0 / durationMs;
                const int i = static_cast<int>(percent);
                const double a = toc[i];
                const double b = i < 99 ? toc[i + 1] : 256.0;
                target = audioBegin + static_cast<long>((a + (b - a) * (percent - i)) / 256.0 * audioBytes);
            }
        } else {
            target = audioBegin + static_cast<long>(std::uint64_t(offsetMs) * info.bitrate_kbps / 8);
        }
    } else {
        target = firstFrame + static_cast<long>(std::uint64_t(offsetMs) * info.bitrate_kbps / 8);
    }

    target = std::min(std::max(target, audioStart), size);
    restartInputAt(target);
    // Progress continues from the offset; the skipped bytes count as played
    // so that the track length estimate stays right.
    playedFrames_ = std::uint64_t(offsetMs) * static_cast<std::uint32_t>(info.hz) / 1000;
    consumedBytes_ = static_cast<std::size_t>(target - audioStart);
    reportedMs_ = offsetMs;
    discardFrames_ = 2;  // their bit reservoir lies before the seek target
}

void AudioPlayer::closeTrack() {
    if (file_ != nullptr) {
        std::fclose(file_);
        file_ = nullptr;
    }
    paused_ = false;
    playingTrack_ = false;
}

void AudioPlayer::refill() {
    const std::size_t read = std::fread(input_ + inputFilled_, 1, kInputSize - inputFilled_, file_);
    inputFilled_ += read;
    if (read == 0) endOfFile_ = true;  // end of file or a read error (SD pulled)
}

bool AudioPlayer::decodeFrame() {
    for (;;) {
        if (!endOfFile_ && inputFilled_ < kRefillBelow) refill();
        if (inputFilled_ == 0) return false;

        mp3dec_frame_info_t info;
        const int samples = mp3dec_decode_frame(decoder_, input_, static_cast<int>(inputFilled_), pcm_, &info);
        if (info.frame_bytes == 0) {
            // No frame in the buffer: at the end of the file the track is
            // over; otherwise the buffer holds only junk, so drop it.
            if (endOfFile_) return false;
            inputFilled_ = 0;
            continue;
        }
        inputFilled_ -= static_cast<std::size_t>(info.frame_bytes);
        std::memmove(input_, input_ + info.frame_bytes, inputFilled_);
        if (samples == 0) continue;  // skipped a non-audio frame
        countFrame(static_cast<std::size_t>(info.frame_bytes), static_cast<std::size_t>(samples), info.hz);
        if (discardFrames_ > 0) {
            --discardFrames_;
            return true;
        }

        std::size_t frames = static_cast<std::size_t>(samples);
        if (info.channels == 1) {
            // Duplicate mono to both slots, back to front so nothing is overwritten.
            for (std::size_t i = frames; i-- > 0;) {
                pcm_[2 * i] = pcm_[i];
                pcm_[2 * i + 1] = pcm_[i];
            }
        }
        std::lock_guard<std::mutex> lock(output_);
        output(pcm_, frames, info.hz);
        return true;
    }
}

// Posts TrackProgress now and then. The track length is estimated from the
// average bitrate so far, which also works for VBR files without a header.
void AudioPlayer::countFrame(std::size_t frameBytes, std::size_t frames, int hz) {
    if (hz <= 0) return;
    consumedBytes_ += frameBytes;
    playedFrames_ += frames;
    const auto elapsedMs = static_cast<std::uint32_t>(playedFrames_ * 1000 / static_cast<std::uint64_t>(hz));
    if (elapsedMs - reportedMs_ < kProgressEveryMs) return;
    reportedMs_ = elapsedMs;
    const std::uint64_t durationMs =
        std::uint64_t{elapsedMs} * std::max(audioBytes_, consumedBytes_) / consumedBytes_;
    sink_(sanja::TrackProgress{playId_, elapsedMs, static_cast<std::uint32_t>(durationMs)});
}

void AudioPlayer::writePcm(std::int16_t* pcm, std::size_t frames, int hz) {
    if (tx_ == nullptr) return;
    std::lock_guard<std::mutex> lock(output_);
    const std::size_t begun = written_ % kDmaBufferFrames;
    if (framesInDma_.load() == 0 && begun > 0) {
        // The last writer left a buffer half full, and the DMA has passed it
        // since: what goes into its rest would be heard after what follows.
        static constexpr std::int16_t kSilence[kDmaBufferFrames * 2] = {};
        write(kSilence, kDmaBufferFrames - begun);
    }
    output(pcm, frames, hz);
}

void AudioPlayer::output(std::int16_t* pcm, std::size_t frames, int hz) {
    const std::int32_t gain = gainQ15_.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < frames * 2; ++i) {
        pcm[i] = static_cast<std::int16_t>((pcm[i] * gain) >> 15);
    }
    setSampleRate(hz);
    write(pcm, frames);
}

void AudioPlayer::write(const std::int16_t* pcm, std::size_t frames) {
    // Buffer by buffer, so that framesInDma_ is never far off while a long
    // block waits for room.
    while (frames > 0) {
        const std::size_t part = std::min(frames, kDmaBufferFrames - written_ % kDmaBufferFrames);
        if (framesInDma_.load() == 0) dmaWasIdle_ = true;
        std::size_t bytes = 0;
        i2s_channel_write(tx_, pcm, part * 2 * sizeof(std::int16_t), &bytes, portMAX_DELAY);
        // Never more than the DMA can hold: while the flash is written, the
        // interrupt is held up and may miss buffers.
        std::uint32_t held = framesInDma_.load();
        while (!framesInDma_.compare_exchange_weak(
            held, std::min<std::uint32_t>(held + part, kDmaBuffers * kDmaBufferFrames))) {
        }
        written_ += part;
        pcm += part * 2;
        frames -= part;
    }
}

// In an interrupt: the DMA has played one buffer and goes on to the next.
bool AudioPlayer::onDmaBufferSent(i2s_chan_handle_t, i2s_event_data_t* event, void* arg) {
    auto* self = static_cast<AudioPlayer*>(arg);
    for (auto& known : self->dmaBuffers_) {
        void* buffer = known.load(std::memory_order_relaxed);
        if (buffer == event->dma_buf) break;
        if (buffer == nullptr) {
            known.store(event->dma_buf, std::memory_order_relaxed);
            break;
        }
    }
    self->bufferSentUs_.store(static_cast<std::uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
    if (self->dmaWasIdle_.exchange(false)) return false;  // it was silence from before the sound
    std::uint32_t held = self->framesInDma_.load();
    while (!self->framesInDma_.compare_exchange_weak(held, held > kDmaBufferFrames ? held - kDmaBufferFrames : 0)) {
    }
    return false;
}

std::size_t AudioPlayer::framesInOutput() const {
    const std::uint32_t held = framesInDma_.load();
    if (held == 0 || dmaWasIdle_.load()) return held;
    // Part of the current buffer has been played already.
    const std::uint32_t us = static_cast<std::uint32_t>(esp_timer_get_time()) - bufferSentUs_.load();
    const std::uint64_t played = std::uint64_t{us} * static_cast<std::uint32_t>(sampleRate_) / 1000000;
    return held - static_cast<std::uint32_t>(
                      std::min<std::uint64_t>({played, std::uint64_t{kDmaBufferFrames}, std::uint64_t{held}}));
}

std::size_t AudioPlayer::silence() {
    std::lock_guard<std::mutex> lock(output_);
    const std::size_t held = framesInOutput();
    for (auto& known : dmaBuffers_) {
        if (void* buffer = known.load()) std::memset(buffer, 0, kDmaBufferFrames * 2 * sizeof(std::int16_t));
    }
    return held;
}

void AudioPlayer::setSampleRate(int hz) {
    if (hz == sampleRate_ || hz <= 0) return;
    i2s_std_clk_config_t clock = I2S_STD_CLK_DEFAULT_CONFIG(static_cast<std::uint32_t>(hz));
    clock.clk_src = I2S_CLK_SRC_APLL;
    i2s_channel_disable(tx_);
    if (i2s_channel_reconfig_std_clock(tx_, &clock) != ESP_OK) {
        ESP_LOGE(kTag, "cannot switch to %d Hz", hz);
    }
    written_ = 0;  // the channel starts over with an empty buffer
    framesInDma_ = 0;
    i2s_channel_enable(tx_);
    sampleRate_ = hz;  // also on failure, so it is not retried every frame
}

void AudioPlayer::trackEnded() {
    closeTrack();
    sink_(sanja::TrackEnded{playId_});
}
