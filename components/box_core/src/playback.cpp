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
    leave(sdSource_);
    source_ = &sdSource_;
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
    leave(spotifySource_);
    source_ = &spotifySource_;
    tracks_.clear();
    cardUid_ = card.uid;
    contextUri_ = context.uri;
    const Position position = positionKeeper_.recall(card.uid);
    trackIndex_ = position.trackIndex;
    time_ = TrackTime{position.offsetMs, 0};
    trackFinished_ = false;
    startingAgain_ = false;
    startContext(position);
}

void Playback::startContext(const Position& from) {
    removedWhileStarting_ = false;
    endedWhileStarting_ = false;
    interrupted_ = false;
    takenOverWhileStarting_ = false;
    state_ = State::Starting;
    if (!spotifyReceiver_->isRegistered()) spotifyReceiver_->registerDevice();
    spotifyWebApi_->startContext(SpotifyStart{++playId_, contextUri_, from});
}

void Playback::leave(Source& next) {
    if (state_ == State::Playing) positionKeeper_.keep(position());  // of the Card switched away from
    if (state_ != State::Stopped && (source_ != &next || next.stopsBeforeOtherContent())) source_->stop();
    state_ = State::Stopped;
    takenOver_ = false;
    beforeSkip_.reset();
}

void Playback::cardForgotten(const CardUid& uid) {
    if (state_ == State::Stopped || uid != cardUid_) return;
    source_->stop();
    state_ = State::Stopped;
    takenOver_ = false;
    beforeSkip_.reset();
    tracks_.clear();
    trackFinished_ = false;
    time_ = {};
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
    if (!from(sdSource_) || playId != playId_) return;  // about a track we moved away from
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
    if (!hasActiveTrack() || takenOver_ || mustStartAgain()) return;
    hear();
    source_->next();
}

void Playback::previous() {
    if (!hasActiveTrack() || takenOver_ || mustStartAgain()) return;
    hear();
    source_->previous(time_.elapsedMs > kPrevRestartsAfterMs || trackIndex_ == 0);
}

void Playback::trackProgress(std::uint32_t playId, TrackTime time) {
    if (!from(sdSource_) || playId != playId_) return;
    time_ = time;
    if (state_ == State::Playing) positionKeeper_.playing(position());
}

void Playback::spotifyStarted(std::uint32_t playId) {
    // Only a Spotify Context starts.
    if (state_ != State::Starting || playId != playId_) {
        // A start the box has moved away from meanwhile: it must not play.
        if (spotifyReceiver_ != nullptr && state_ != State::Starting) spotifyReceiver_->stop();
        return;
    }
    state_ = State::Playing;
    if (endedWhileStarting_) {
        contentEnded();
        return;
    }
    if (takenOverWhileStarting_) {
        removedWhileStarting_ = false;
        spotifyTakenOver(playId);
        return;
    }
    if (removedWhileStarting_) {
        removedWhileStarting_ = false;
        pause();
    }
}

bool Playback::spotifyStartFailed(std::uint32_t playId) {
    if (state_ != State::Starting || playId != playId_) return false;
    removedWhileStarting_ = false;
    if (startingAgain_) {
        state_ = State::Paused;
        interrupted_ = true;
    } else {
        state_ = State::Stopped;
        time_ = {};
    }
    spotifyReceiver_->stop();  // Spotify may have carried it out and only its answer is missing
    return true;
}

void Playback::spotifyTrackPlaying(std::uint32_t trackIndex, TrackTime time) {
    if (!from(spotifySource_) || takenOver_) return;
    const bool skipped = beforeSkip_.has_value();
    if (spotifyReceiver_->skipsByItself()) {
        if (!hear()) return;  // about the track before the skip
    } else {
        trackIndex_ = trackIndex;
        time_ = time;
    }
    if (state_ == State::Playing) {
        positionKeeper_.playing(position());
    } else if (skipped) {
        positionKeeper_.keep(position());  // the Card came off before it was known
    }
}

void Playback::spotifyContextEnded() {
    if (state_ == State::Starting) {
        endedWhileStarting_ = true;  // it started close to its end
        return;
    }
    if (!from(spotifySource_) || takenOver_) return;
    if (beforeSkip_ && !hear()) return;  // it ended just before the skip, which goes on
    contentEnded();
}

void Playback::spotifyTakenOver(std::uint32_t playId) {
    if (playId != 0 && playId != playId_) return;  // about a start we moved away from
    if (state_ == State::Starting && playId != 0) {
        takenOverWhileStarting_ = true;
        return;
    }
    if (!from(spotifySource_)) return;
    if (state_ == State::Playing) positionKeeper_.keep(position());
    state_ = State::Paused;
    takenOver_ = true;
}

bool Playback::spotifySoundStayedAway() {
    if (!from(spotifySource_) || state_ != State::Playing) return false;
    state_ = State::Paused;
    returnToPosition();  // while the receiver still knows what was heard
    interrupted_ = true;
    spotifyReceiver_->stop();  // sound that comes back late must not be heard
    positionKeeper_.keep(position());
    return true;
}

bool Playback::mustStartAgain() const {
    return from(spotifySource_) && state_ == State::Paused && !takenOver_ &&
           (interrupted_ || !spotifyReceiver_->canResume());
}

void Playback::releaseSdFolder(const std::string& folderPath) {
    if (!from(sdSource_) || !sameName(folderPath_, folderPath)) return;
    if (!trackFinished_) positionKeeper_.keep(position());
    tracks_.clear();
    state_ = State::Stopped;
    player_.stop();
}

void Playback::powerOff() {
    if (state_ == State::Playing) positionKeeper_.keep(position());
    if (state_ != State::Stopped) source_->stop();
    state_ = State::Stopped;
}

std::uint16_t Playback::progressPerMille() const { return state_ == State::Stopped ? 0 : time_.perMille(); }

void Playback::pause() {
    state_ = State::Paused;
    source_->pause();
    positionKeeper_.keep(position());
}

NowPlaying Playback::nowPlaying() const {
    NowPlaying now;
    if (state_ == State::Stopped) return now;
    now.state = state_ == State::Paused ? NowPlaying::State::Paused : NowPlaying::State::Playing;
    now.trackNumber = static_cast<std::uint32_t>(trackIndex_ + 1);
    if (!tracks_.empty()) {
        const std::string& path = tracks_[trackIndex_];
        now.trackName = path.substr(path.rfind('/') + 1);
        now.trackCount = static_cast<std::uint32_t>(tracks_.size());
    }  // a Spotify Context: the receiver reports neither track names nor the count
    now.time = time_;
    return now;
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
    time_ = {};
    beforeSkip_.reset();
    positionKeeper_.forget();
}

void Playback::playTrack(std::size_t index, std::uint32_t offsetMs) {
    trackIndex_ = index;
    trackFinished_ = false;
    time_ = TrackTime{offsetMs, 0};
    state_ = State::Playing;
    player_.play(tracks_[index], ++playId_, offsetMs);
}

Position Playback::position() {
    hear();
    return beforeSkip_.value_or(Position{static_cast<std::uint32_t>(trackIndex_), time_.elapsedMs});
}

bool Playback::hear() {
    if (!from(spotifySource_)) return false;
    const auto heard = spotifyReceiver_->heardTrack();
    if (!heard) return false;
    trackIndex_ = heard->index;
    time_ = heard->time;
    beforeSkip_.reset();
    return true;
}

void Playback::returnToPosition() {
    const Position kept = position();
    if (!beforeSkip_) return;
    beforeSkip_.reset();
    trackIndex_ = kept.trackIndex;
    time_ = TrackTime{kept.offsetMs, 0};
}

void Playback::skipTo(std::size_t trackIndex) {
    beforeSkip_ = position();
    trackIndex_ = trackIndex;
    time_ = {};
    state_ = State::Playing;
}

// An SD Folder: the Player plays one file at a time; the box knows the tracks.

void Playback::SdFolderSource::pause() { p_.player_.pause(); }

void Playback::SdFolderSource::resume() {
    if (p_.trackFinished_) {
        p_.playNextTrack();
        return;
    }
    p_.state_ = State::Playing;
    p_.player_.resume();
}

void Playback::SdFolderSource::stop() { p_.player_.stop(); }

void Playback::SdFolderSource::next() {
    if (p_.trackIndex_ + 1 < p_.tracks_.size()) p_.playTrack(p_.trackIndex_ + 1);
}

void Playback::SdFolderSource::previous(bool restart) {
    p_.playTrack(restart ? p_.trackIndex_ : p_.trackIndex_ - 1);
}

// A Spotify Context: the receiver knows the tracks and where the Context
// ends; it reports the track it plays.

void Playback::SpotifySource::pause() { p_.spotifyReceiver_->pause(); }

void Playback::SpotifySource::resume() {
    if (p_.mustStartAgain()) {
        p_.returnToPosition();
        p_.startingAgain_ = true;
        p_.startContext(p_.position());
        return;
    }
    p_.state_ = State::Playing;
    p_.spotifyReceiver_->resume();
}

void Playback::SpotifySource::stop() {
    if (!p_.takenOver_) p_.spotifyReceiver_->stop();  // else it has let go already
}

void Playback::SpotifySource::next() {
    if (p_.spotifyReceiver_->skipsByItself()) {
        p_.skipTo(p_.trackIndex_ + 1);
    } else if (p_.state_ == State::Paused) {
        resume();
    }
    p_.spotifyReceiver_->next();
}

void Playback::SpotifySource::previous(bool restart) {
    if (p_.spotifyReceiver_->skipsByItself()) {
        p_.skipTo(restart ? p_.trackIndex_ : p_.trackIndex_ - 1);
    } else if (p_.state_ == State::Paused) {
        resume();
    }
    if (restart) {
        p_.spotifyReceiver_->restartTrack();
    } else {
        p_.spotifyReceiver_->previous();
    }
}

}  // namespace sanja
