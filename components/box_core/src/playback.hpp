#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/now_playing.hpp"
#include "box_core/ports.hpp"
#include "position_keeper.hpp"

namespace sanja {

// Playback: plays the Content of the Card on the box through the Player,
// track by track.
class Playback {
public:
    Playback(SdFiles& sdFiles, Player& player, Storage& storage)
        : sdFiles_(sdFiles), player_(player), positionKeeper_(storage) {}

    void cardPlaced(const Card& card);
    void cardRemoved();
    void trackEnded(std::uint32_t playId);
    void playPause();
    void next();  // skips to the next track; nothing on the last one
    // Restarts the current track, or goes to the previous one when the
    // current track has just started (3 s rule).
    void previous();
    void trackProgress(std::uint32_t playId, std::uint32_t elapsedMs, std::uint32_t durationMs);
    // Files of this SD Folder are about to be deleted: if the Content
    // playing or paused is that folder, playback stops and keeps its
    // Position, so the Player has closed the file before it goes.
    void releaseSdFolder(const std::string& folderPath);
    // The Card's Content or the Card itself is gone (reassigned or deleted):
    // if it is playing or paused, stop without keeping its Position.
    void cardForgotten(const CardUid& uid);

    // The box powers off: keeps the Position and stops the Player.
    void powerOff();

    // Whether a track is playing (not paused).
    bool isPlaying() const { return state_ == State::Playing; }
    // Whether a track is playing or paused.
    bool hasTrack() const { return state_ != State::Stopped; }
    // How far the current track has played, 0..1000; 0 without a track.
    std::uint16_t progressPerMille() const;
    // The state and track; the Card's name is left for the caller.
    NowPlaying nowPlaying() const;
    // The Card whose Content is playing or paused.
    const CardUid& card() const { return cardUid_; }

private:
    enum class State { Stopped, Playing, Paused };

    void resume();
    void playTrack(std::size_t index, std::uint32_t offsetMs = 0);
    void playNextTrack();  // or stop when the Content has ended
    Position position() const;

    SdFiles& sdFiles_;
    Player& player_;
    PositionKeeper positionKeeper_;
    State state_ = State::Stopped;
    CardUid cardUid_;  // the Card whose Content is playing or paused
    std::string folderPath_;  // the SD Folder playing or paused
    std::vector<std::string> tracks_;  // full paths, in play order
    std::size_t trackIndex_ = 0;
    std::uint32_t playId_ = 0;   // of the track the Player was last told to play
    bool trackFinished_ = false;  // the current track ended while paused
    std::uint32_t elapsedMs_ = 0;   // of the current track, as last reported
    std::uint32_t durationMs_ = 0;  // of the current track, 0 = unknown
};

}  // namespace sanja
