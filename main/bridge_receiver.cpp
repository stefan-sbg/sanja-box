#include "bridge_receiver.hpp"

void BridgeReceiver::heard(const sanja::SoundMarker& marker, EventSink sink) {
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
    sound_.play(sanja::playRequest(start.contextUri, start.from.trackIndex, start.from.offsetMs));
    return true;
}

void BridgeReceiver::contextStarted(std::uint32_t playId) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (playId == wantedPlayId_) sound_.expectSound();
}

void BridgeReceiver::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    wantedPlayId_ = 0;
    sound_.stop();
}
