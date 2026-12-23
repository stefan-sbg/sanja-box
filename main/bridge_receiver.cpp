#include "bridge_receiver.hpp"

void BridgeReceiver::heard(const sanja::SoundMarker& marker, EventSink sink) {
    if (marker.takenOver) {
        std::uint32_t playId;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            playId = startedPlayId_;
        }
        // Without an ID the core would take it for whatever plays.
        if (playId != 0) sink(sanja::SpotifyTakenOver{playId});
        return;
    }
    if (marker.end) {
        sink(sanja::SpotifyContextEnded{});
        return;
    }
    const sanja::SoundTrack& track = marker.track;
    sink(sanja::SpotifyTrackPlaying{track.index, sanja::TrackTime{track.offsetMs, track.durationMs}});
}

void BridgeReceiver::startRequested(std::uint32_t playId) {
    std::lock_guard<std::mutex> lock(mutex_);
    wantedPlayId_ = playId;
}

bool BridgeReceiver::startingContext(const sanja::SpotifyStart& start) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (start.playId != wantedPlayId_) return false;
    startedPlayId_ = start.playId;
    sound_.play(sanja::playRequest(start.contextUri, start.from.trackIndex, start.from.offsetMs));
    return true;
}

void BridgeReceiver::contextStarted(std::uint32_t playId) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (playId == wantedPlayId_) sound_.expectSound();
}

std::optional<sanja::HeardTrack> BridgeReceiver::heardTrack() const {
    const auto heard = sound_.heardTrack();
    if (!heard) return std::nullopt;
    return sanja::HeardTrack{heard->index, sanja::TrackTime{heard->offsetMs, heard->durationMs}};
}

void BridgeReceiver::skip(const char* to) {
    // Nothing more comes, e.g. because the link is gone: what is there plays
    // out, also if it was paused, as the core expects after a skip.
    if (!sound_.skip(to)) sound_.resume();
}

void BridgeReceiver::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    wantedPlayId_ = 0;
    sound_.stop();
}
