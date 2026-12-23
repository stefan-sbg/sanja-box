#include "bridge_link/sound_stream.hpp"

#include <algorithm>
#include <cstring>

namespace sanja {

namespace {

constexpr std::uint64_t kStartFrames = SoundStream::kSampleRate / 2;
// About 93 ms: often enough to keep the buffer full, rarely enough to not
// load the Wi-Fi with small packets.
constexpr std::uint64_t kCreditStep = 4096;
constexpr std::uint64_t kProgressFrames = SoundStream::kSampleRate / 2;
constexpr std::uint32_t kReportEveryMs = 10000;
constexpr std::uint32_t kStaysAwayAfterMs = 10000;
constexpr std::size_t kMaxMarkers = 64;  // within the buffer's two seconds

std::string bigEndian(std::uint32_t value) {
    std::string bytes;
    for (int shift = 24; shift >= 0; shift -= 8) bytes += static_cast<char>(value >> shift);
    return bytes;
}

std::uint32_t msOf(std::uint64_t frames) {
    return static_cast<std::uint32_t>(frames * 1000 / SoundStream::kSampleRate);
}

}  // namespace

std::string playRequest(const std::string& contextUri, std::uint32_t trackIndex, std::uint32_t offsetMs) {
    // The core only knows URIs of letters, digits and colons.
    return R"({"type":"play","context":")" + contextUri + R"(","index":)" + std::to_string(trackIndex) +
           R"(,"offsetMs":)" + std::to_string(offsetMs) + "}";
}

std::uint32_t SoundStream::start(const std::string& request, std::uint32_t nowMs) {
    endDropout(nowMs);
    discard();
    number_ = ++lastNumber_;
    fed_ = linkOpen_;
    reportedMs_ = nowMs;
    if (fed_) requests_.push_back(LinkFrame{kLinkControl, number_, request});
    return number_;
}

void SoundStream::stop(std::uint32_t nowMs) {
    if (number_ != 0 && fed_) requests_.push_back(LinkFrame{kLinkControl, number_, R"({"type":"stop"})"});
    endDropout(nowMs);
    discard();
}

bool SoundStream::skip(const std::string& to, std::uint32_t nowMs) {
    if (number_ == 0 || !fed_) return false;
    std::string request = R"({"type":"skip","to":")" + to + "\"";
    if (const auto heard = heardTrack()) {
        request += R"(,"heardIndex":)" + std::to_string(heard->index) + R"(,"heardMs":)" +
                   std::to_string(heard->offsetMs);
    }
    const bool expected = expected_;
    start(request + "}", nowMs);
    skipped_ = true;
    if (expected) expectSound(nowMs);
    return true;
}

void SoundStream::discard() {
    number_ = 0;
    fed_ = false;
    skipped_ = false;
    granted_ = received_ = read_ = heard_ = progressAt_ = 0;
    endAt_.reset();
    markers_.clear();
    track_.reset();
    filling_ = true;
    paused_ = false;
    expected_ = away_ = false;
    heardThen_ = 0;
    takenOver_ = false;
    lowest_.reset();
}

void SoundStream::linkClosed() {
    linkOpen_ = false;
    fed_ = false;
    requests_.clear();
}

bool SoundStream::sound(std::uint32_t stream, const std::uint8_t* data, std::size_t size) {
    if (size % kFrameBytes != 0) return false;
    if (stream != number_ || !fed_) return true;
    const std::size_t frames = size / kFrameBytes;
    if ((endAt_ && frames > 0) || received_ + frames > granted_) return false;
    const std::size_t at = received_ % capacity_;
    const std::size_t first = std::min(frames, capacity_ - at);
    std::memcpy(memory_ + at * kFrameBytes, data, first * kFrameBytes);
    std::memcpy(memory_, data + first * kFrameBytes, (frames - first) * kFrameBytes);
    received_ += frames;
    return true;
}

bool SoundStream::marker(std::uint32_t stream, const SoundMarker& marker) {
    if (stream != number_ || !fed_) return true;
    if (endAt_ || markers_.size() >= kMaxMarkers) return false;
    if (marker.end) endAt_ = received_;
    markers_.push_back(Placed{received_, marker});
    return true;
}

void SoundStream::lost(std::uint32_t stream, bool takenOver) {
    if (stream != number_ || !fed_) return;
    fed_ = false;
    requests_.clear();
    if (!takenOver) return;
    silentSinceMs_.reset();  // this silence is no dropout
    discard();
    takenOver_ = true;
}

std::size_t SoundStream::read(std::int16_t* pcm, std::size_t maxFrames, std::size_t inOutput, std::uint32_t nowMs) {
    if (number_ == 0 || paused_) return 0;
    heard(inOutput);
    const std::uint64_t waiting = received_ - read_;
    if (filling_) {
        if (waiting < kStartFrames && !endAt_) return 0;
        filling_ = false;
        endDropout(nowMs);
    }
    // Towards the end the buffer runs empty as it should.
    if (!endAt_) lowest_ = std::min(lowest_.value_or(capacity_), received_ - heard_);
    if (waiting == 0) {
        if (inOutput == 0 && !endAt_) {  // silent from now on
            ++dropouts_;
            silentSinceMs_ = nowMs;
            filling_ = true;
        }
        return 0;
    }
    const std::size_t frames = std::min<std::uint64_t>(maxFrames, waiting);
    const std::size_t at = read_ % capacity_;
    const std::size_t first = std::min(frames, capacity_ - at);
    std::memcpy(pcm, memory_ + at * kFrameBytes, first * kFrameBytes);
    std::memcpy(pcm + first * 2, memory_, (frames - first) * kFrameBytes);
    read_ += frames;
    return frames;
}

void SoundStream::heard(std::size_t inOutput) {
    // The output may hold silence too, so this can point to before what was
    // heard already.
    if (read_ <= heard_ + inOutput) return;
    heard_ = read_ - inOutput;
    if (heard_ == endAt_) reportDue_ = true;
}

bool SoundStream::pause(std::uint32_t nowMs) {
    if (number_ == 0 || paused_ || heard_ == endAt_) return false;
    endDropout(nowMs);
    paused_ = true;
    if (fed_) requests_.push_back(LinkFrame{kLinkControl, number_, R"({"type":"pause"})"});
    return true;
}

void SoundStream::resume() {
    if (!paused_) return;
    paused_ = false;
    if (fed_) requests_.push_back(LinkFrame{kLinkControl, number_, R"({"type":"resume"})"});
}

void SoundStream::expectSound(std::uint32_t nowMs) {
    if (number_ == 0) return;
    expected_ = true;
    quietSinceMs_ = nowMs;
}

bool SoundStream::soundStaysAway(std::uint32_t nowMs) {
    if (!expected_ || paused_ || heard_ == endAt_ || heard_ != heardThen_) {
        heardThen_ = heard_;
        quietSinceMs_ = nowMs;
        return false;
    }
    if (nowMs - quietSinceMs_ < kStaysAwayAfterMs) return false;
    quietSinceMs_ = nowMs;
    away_ = true;
    return true;
}

void SoundStream::silenced(std::size_t inOutput) {
    heard(inOutput);
    read_ = heard_;
}

void SoundStream::endDropout(std::uint32_t nowMs) {
    if (!silentSinceMs_) return;
    silentMs_ += nowMs - *silentSinceMs_;
    silentSinceMs_.reset();
    reportDue_ = true;
}

std::optional<SoundMarker> SoundStream::nextHeard() {
    if (takenOver_) {
        takenOver_ = false;
        SoundMarker marker;
        marker.takenOver = true;
        return marker;
    }
    if (markers_.empty()) return std::nullopt;
    const Placed next = markers_.front();
    // A Track is heard with its first sound; at the end of the stream there
    // may be none. Where a skip goes is known before.
    const bool announced = skipped_ && next.at == 0;
    if (heard_ < next.at || (heard_ == next.at && next.at != endAt_ && !announced && !away_)) return std::nullopt;
    markers_.pop_front();
    if (!next.marker.end) track_ = next;
    progressAt_ = next.at;
    return next.marker;
}

std::optional<SoundTrack> SoundStream::heardTrack() const {
    if (!track_) return std::nullopt;
    SoundTrack track = track_->marker.track;
    track.offsetMs += msOf(heard_ - track_->at);
    return track;
}

std::optional<SoundTrack> SoundStream::nextProgress() {
    if (!track_ || heard_ < progressAt_ + kProgressFrames) return std::nullopt;
    progressAt_ = heard_;
    return heardTrack();
}

bool SoundStream::isPlaying() const {
    if (number_ == 0 || paused_ || heard_ == endAt_) return false;
    return fed_ || received_ > heard_;
}

std::vector<LinkFrame> SoundStream::takeFrames(std::uint32_t nowMs, int signalDbm) {
    std::vector<LinkFrame> frames;
    frames.swap(requests_);
    if (!fed_) return frames;
    const std::uint64_t credit = heard_ + capacity_ - granted_;
    if (!endAt_ && (credit >= kCreditStep || granted_ == 0)) {
        granted_ += credit;
        frames.push_back(LinkFrame{kLinkCredit, number_, bigEndian(static_cast<std::uint32_t>(credit * kFrameBytes))});
    }
    if (reportDue_ || (isPlaying() && nowMs - reportedMs_ >= kReportEveryMs)) {
        frames.push_back(LinkFrame{kLinkControl, number_, report(nowMs, signalDbm)});
        reportedMs_ = nowMs;
        reportDue_ = false;
        lowest_.reset();
    }
    return frames;
}

std::string SoundStream::report(std::uint32_t nowMs, int signalDbm) const {
    const std::uint64_t buffered = received_ - heard_;
    const auto field = [](const char* name, long long value) {
        return ",\"" + std::string(name) + "\":" + std::to_string(value);
    };
    return R"({"type":"stats")" + field("heardMs", msOf(heard_)) + field("bufferedMs", msOf(buffered)) +
           field("lowestMs", msOf(lowest_.value_or(buffered))) + field("dropouts", dropouts_) +
           field("silentMs", silentMs_ + (silentSinceMs_ ? nowMs - *silentSinceMs_ : 0)) +
           field("signal", signalDbm) + "}";
}

}  // namespace sanja
