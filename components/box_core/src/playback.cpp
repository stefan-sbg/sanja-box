#include "playback.hpp"

#include <algorithm>

#include "file_names.hpp"
#include "sd_folder.hpp"

namespace sanja {

namespace {

// Prev restarts the current track once more than this has played.
constexpr std::uint32_t kPrevRestartsAfterMs = 3000;

}  // namespace

void Playback::cardPlaced(const Card& card) {
    if (state_ == State::Playing && card.uid == cardUid_) return;
    if (state_ == State::Paused && card.uid == cardUid_) {
        resume();
        return;
    }
    const auto* folder = std::get_if<SdFolder>(&card.content);
    if (folder == nullptr) return;
    auto tracks = tracksOf(*folder, sdFiles_.list(folder->path));
    if (tracks.empty()) return;
    if (state_ == State::Playing) positionKeeper_.keep(position());  // of the Card switched away from
    tracks_ = std::move(tracks);
    cardUid_ = card.uid;
    folderPath_ = folder->path;
    const Position position = positionKeeper_.recall(card.uid);
    if (position.trackIndex < tracks_.size()) {
        playTrack(position.trackIndex, position.offsetMs);
    } else {
        playTrack(0);  // files were removed from the folder since
    }
}

void Playback::cardForgotten(const CardUid& uid) {
    if (state_ == State::Stopped || uid != cardUid_) return;
    player_.stop();
    state_ = State::Stopped;
    tracks_.clear();
    trackFinished_ = false;
    elapsedMs_ = 0;
    durationMs_ = 0;
}

void Playback::cardRemoved() {
    if (state_ != State::Playing) return;
    state_ = State::Paused;
    player_.pause();
    positionKeeper_.keep(position());
}

void Playback::trackEnded(std::uint32_t playId) {
    if (state_ == State::Stopped || playId != playId_) return;  // about a track we moved away from
    if (state_ == State::Paused) {
        // The track ran out just before the Player got the pause: the next
        // placement continues with the next track, or from the beginning.
        trackFinished_ = true;
        if (trackIndex_ + 1 < tracks_.size()) {
            positionKeeper_.keep(Position{static_cast<std::uint32_t>(trackIndex_ + 1), 0});
        } else {
            positionKeeper_.forget();
        }
        return;
    }
    playNextTrack();
}

void Playback::playPause() {
    if (state_ == State::Playing) {
        state_ = State::Paused;
        player_.pause();
        positionKeeper_.keep(position());
    } else if (state_ == State::Paused) {
        resume();
    }
}

void Playback::next() {
    if (state_ == State::Stopped || trackIndex_ + 1 >= tracks_.size()) return;
    playTrack(trackIndex_ + 1);
}

void Playback::previous() {
    if (state_ == State::Stopped) return;
    const bool restart = elapsedMs_ > kPrevRestartsAfterMs || trackIndex_ == 0;
    playTrack(restart ? trackIndex_ : trackIndex_ - 1);
}

void Playback::trackProgress(std::uint32_t playId, std::uint32_t elapsedMs, std::uint32_t durationMs) {
    if (state_ == State::Stopped || playId != playId_) return;
    elapsedMs_ = elapsedMs;
    durationMs_ = durationMs;
    if (state_ == State::Playing) positionKeeper_.playing(position());
}

void Playback::releaseSdFolder(const std::string& folderPath) {
    if (state_ == State::Stopped || !sameName(folderPath_, folderPath)) return;
    if (!trackFinished_) positionKeeper_.keep(position());
    tracks_.clear();
    state_ = State::Stopped;
    player_.stop();
}

void Playback::powerOff() {
    if (state_ == State::Playing) positionKeeper_.keep(position());
    if (state_ != State::Stopped) player_.stop();
    state_ = State::Stopped;
}

std::uint16_t Playback::progressPerMille() const {
    if (state_ == State::Stopped || durationMs_ == 0) return 0;
    // 64 bits: audiobook tracks can be longer than 4.3 million ms / 1000.
    const std::uint64_t perMille = std::uint64_t{elapsedMs_} * 1000 / durationMs_;
    return static_cast<std::uint16_t>(std::min<std::uint64_t>(perMille, 1000));
}

NowPlaying Playback::nowPlaying() const {
    NowPlaying now;
    if (state_ == State::Stopped) return now;
    now.state = state_ == State::Playing ? NowPlaying::State::Playing : NowPlaying::State::Paused;
    const std::string& path = tracks_[trackIndex_];
    now.trackName = path.substr(path.rfind('/') + 1);
    now.trackNumber = static_cast<std::uint32_t>(trackIndex_ + 1);
    now.trackCount = static_cast<std::uint32_t>(tracks_.size());
    now.elapsedMs = elapsedMs_;
    now.durationMs = durationMs_;
    return now;
}

void Playback::resume() {
    if (trackFinished_) {
        playNextTrack();
    } else {
        state_ = State::Playing;
        player_.resume();
    }
}

void Playback::playNextTrack() {
    if (trackIndex_ + 1 < tracks_.size()) {
        playTrack(trackIndex_ + 1);
    } else {
        // The Content ended: next time the Card starts from the beginning.
        tracks_.clear();
        state_ = State::Stopped;
        player_.stop();
        positionKeeper_.forget();
    }
}

void Playback::playTrack(std::size_t index, std::uint32_t offsetMs) {
    trackIndex_ = index;
    trackFinished_ = false;
    elapsedMs_ = offsetMs;
    durationMs_ = 0;
    state_ = State::Playing;
    player_.play(tracks_[index], ++playId_, offsetMs);
}

Position Playback::position() const { return Position{static_cast<std::uint32_t>(trackIndex_), elapsedMs_}; }

}  // namespace sanja
