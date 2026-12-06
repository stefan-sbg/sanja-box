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
    if (card.uid == cardUid_) {
        if (state_ == State::Playing) return;
        if (state_ == State::Starting) {
            removedWhileStarting_ = false;
            return;
        }
        if (state_ == State::Paused && !takenOver_) {
            resume();
            return;
        }
        // Taken over: the receiver lets go of the Context, so it starts
        // anew on the box, at the kept Position.
    }
    if (const auto* folder = std::get_if<SdFolder>(&card.content)) {
        placeSdFolder(card, *folder);
    } else {
        placeSpotifyContext(card, std::get<SpotifyContext>(card.content));
    }
}

void Playback::placeSdFolder(const Card& card, const SdFolder& folder) {
    auto tracks = tracksOf(folder, sdFiles_.list(folder.path));
    if (tracks.empty()) return;
    leave(Source::SdFolder);
    source_ = Source::SdFolder;
    tracks_ = std::move(tracks);
    cardUid_ = card.uid;
    folderPath_ = folder.path;
    const Position position = positionKeeper_.recall(card.uid);
    if (position.trackIndex < tracks_.size()) {
        playTrack(position.trackIndex, position.offsetMs);
    } else {
        playTrack(0);  // files were removed from the folder since
    }
}

void Playback::placeSpotifyContext(const Card& card, const SpotifyContext& context) {
    if (spotifyReceiver_ == nullptr || spotifyWebApi_ == nullptr) return;
    leave(Source::Spotify);
    source_ = Source::Spotify;
    tracks_.clear();
    cardUid_ = card.uid;
    const Position position = positionKeeper_.recall(card.uid);
    trackIndex_ = position.trackIndex;
    elapsedMs_ = position.offsetMs;
    durationMs_ = 0;
    trackFinished_ = false;
    removedWhileStarting_ = false;
    state_ = State::Starting;
    if (!spotifyReceiver_->isRegistered()) spotifyReceiver_->registerDevice();
    spotifyWebApi_->startContext(SpotifyStart{++playId_, context.uri, position});
}

void Playback::leave(Source next) {
    if (state_ == State::Playing) positionKeeper_.keep(position());  // of the Card switched away from
    // The Player simply plays the next track; the receiver must let go.
    if (state_ != State::Stopped && (source_ != next || source_ == Source::Spotify)) stop();
    state_ = State::Stopped;
    takenOver_ = false;
}

void Playback::cardForgotten(const CardUid& uid) {
    if (state_ == State::Stopped || uid != cardUid_) return;
    stop();
    state_ = State::Stopped;
    takenOver_ = false;
    tracks_.clear();
    trackFinished_ = false;
    elapsedMs_ = 0;
    durationMs_ = 0;
}

void Playback::cardRemoved() {
    if (state_ == State::Starting) {
        removedWhileStarting_ = true;
        return;
    }
    if (state_ != State::Playing) return;
    pause();
}

void Playback::trackEnded(std::uint32_t playId) {
    if (state_ == State::Stopped || source_ != Source::SdFolder || playId != playId_) return;  // about a track we moved away from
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
    if (takenOver_) return;  // only the Card takes playback back
    if (state_ == State::Playing) {
        pause();
    } else if (state_ == State::Paused) {
        resume();
    }
}

void Playback::next() {
    if ((state_ != State::Playing && state_ != State::Paused) || takenOver_) return;
    if (source_ == Source::Spotify) {
        // The receiver knows where the Context ends; it reports the new track.
        if (state_ == State::Paused) resume();
        spotifyReceiver_->next();
        return;
    }
    if (trackIndex_ + 1 >= tracks_.size()) return;
    playTrack(trackIndex_ + 1);
}

void Playback::previous() {
    if ((state_ != State::Playing && state_ != State::Paused) || takenOver_) return;
    const bool restart = elapsedMs_ > kPrevRestartsAfterMs || trackIndex_ == 0;
    if (source_ == Source::Spotify) {
        if (state_ == State::Paused) resume();
        if (restart) {
            spotifyReceiver_->restartTrack();
        } else {
            spotifyReceiver_->previous();
        }
        return;
    }
    playTrack(restart ? trackIndex_ : trackIndex_ - 1);
}

void Playback::trackProgress(std::uint32_t playId, std::uint32_t elapsedMs, std::uint32_t durationMs) {
    if (state_ == State::Stopped || source_ != Source::SdFolder || playId != playId_) return;
    elapsedMs_ = elapsedMs;
    durationMs_ = durationMs;
    if (state_ == State::Playing) positionKeeper_.playing(position());
}

void Playback::spotifyStarted(std::uint32_t playId) {
    if (state_ != State::Starting || source_ != Source::Spotify || playId != playId_) {
        // A start the box has moved away from meanwhile: it must not play.
        if (spotifyReceiver_ != nullptr && !(source_ == Source::Spotify && state_ == State::Starting)) {
            spotifyReceiver_->stop();
        }
        return;
    }
    state_ = State::Playing;
    if (removedWhileStarting_) {
        removedWhileStarting_ = false;
        pause();
    }
}

bool Playback::spotifyStartFailed(std::uint32_t playId) {
    if (state_ != State::Starting || source_ != Source::Spotify || playId != playId_) return false;
    state_ = State::Stopped;
    removedWhileStarting_ = false;
    elapsedMs_ = 0;
    durationMs_ = 0;
    return true;
}

void Playback::spotifyTrackPlaying(std::uint32_t trackIndex, std::uint32_t elapsedMs, std::uint32_t durationMs) {
    if (source_ != Source::Spotify || (state_ != State::Playing && state_ != State::Paused) || takenOver_) return;
    trackIndex_ = trackIndex;
    elapsedMs_ = elapsedMs;
    durationMs_ = durationMs;
    if (state_ == State::Playing) positionKeeper_.playing(position());
}

void Playback::spotifyContextEnded() {
    if (source_ != Source::Spotify || (state_ != State::Playing && state_ != State::Paused) || takenOver_) return;
    contentEnded();
}

void Playback::spotifyTakenOver() {
    if (source_ != Source::Spotify || (state_ != State::Playing && state_ != State::Paused)) return;
    if (state_ == State::Playing) positionKeeper_.keep(position());
    state_ = State::Paused;
    takenOver_ = true;
}

void Playback::releaseSdFolder(const std::string& folderPath) {
    if (state_ == State::Stopped || source_ != Source::SdFolder || !sameName(folderPath_, folderPath)) return;
    if (!trackFinished_) positionKeeper_.keep(position());
    tracks_.clear();
    state_ = State::Stopped;
    player_.stop();
}

void Playback::powerOff() {
    if (state_ == State::Playing) positionKeeper_.keep(position());
    if (state_ != State::Stopped) stop();
    state_ = State::Stopped;
}

std::uint16_t Playback::progressPerMille() const {
    if (state_ == State::Stopped || durationMs_ == 0) return 0;
    // 64 bits: audiobook tracks can be longer than 4.3 million ms / 1000.
    const std::uint64_t perMille = std::uint64_t{elapsedMs_} * 1000 / durationMs_;
    return static_cast<std::uint16_t>(std::min<std::uint64_t>(perMille, 1000));
}

void Playback::pause() {
    state_ = State::Paused;
    if (source_ == Source::Spotify) {
        spotifyReceiver_->pause();
    } else {
        player_.pause();
    }
    positionKeeper_.keep(position());
}

NowPlaying Playback::nowPlaying() const {
    NowPlaying now;
    if (state_ == State::Stopped) return now;
    now.state = state_ == State::Paused ? NowPlaying::State::Paused : NowPlaying::State::Playing;
    now.trackNumber = static_cast<std::uint32_t>(trackIndex_ + 1);
    if (source_ == Source::SdFolder) {
        const std::string& path = tracks_[trackIndex_];
        now.trackName = path.substr(path.rfind('/') + 1);
        now.trackCount = static_cast<std::uint32_t>(tracks_.size());
    }  // a Spotify Context: the receiver reports neither track names nor the count
    now.elapsedMs = elapsedMs_;
    now.durationMs = durationMs_;
    return now;
}

void Playback::resume() {
    if (source_ == Source::Spotify) {
        state_ = State::Playing;
        spotifyReceiver_->resume();
    } else if (trackFinished_) {
        playNextTrack();
    } else {
        state_ = State::Playing;
        player_.resume();
    }
}

void Playback::stop() {
    if (source_ == Source::Spotify) {
        if (!takenOver_) spotifyReceiver_->stop();  // else it has let go already
    } else {
        player_.stop();
    }
}

void Playback::playNextTrack() {
    if (trackIndex_ + 1 < tracks_.size()) {
        playTrack(trackIndex_ + 1);
    } else {
        player_.stop();
        contentEnded();
    }
}

// The Content ended: next time the Card starts from the beginning.
void Playback::contentEnded() {
    tracks_.clear();
    state_ = State::Stopped;
    elapsedMs_ = 0;
    durationMs_ = 0;
    positionKeeper_.forget();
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
