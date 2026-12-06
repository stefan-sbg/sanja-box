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

// Playback: plays the Content of the Card on the box, track by track. An SD
// Folder plays through the Player; a Spotify Context through the box's
// Spotify Connect receiver, started by the Spotify Web API. Buttons,
// progress and the Position work the same for both.
class Playback {
public:
    Playback(SdFiles& sdFiles, Player& player, Storage& storage, SpotifyReceiver* spotifyReceiver,
             SpotifyWebApi* spotifyWebApi)
        : sdFiles_(sdFiles),
          player_(player),
          spotifyReceiver_(spotifyReceiver),
          spotifyWebApi_(spotifyWebApi),
          positionKeeper_(storage) {}

    // A Spotify Context is only started when the caller found the box ready
    // for Spotify (Wi-Fi, the Child's Spotify Account, the ports).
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

    // Answers of the Spotify Web API and reports of the receiver.
    void spotifyStarted(std::uint32_t playId);
    // True if this was the start the Child is waiting for: it failed.
    bool spotifyStartFailed(std::uint32_t playId);
    void spotifyTrackPlaying(std::uint32_t trackIndex, std::uint32_t elapsedMs, std::uint32_t durationMs);
    void spotifyContextEnded();
    // Another device took over the Child's Spotify Account: a Context
    // playing or paused on the box pauses and keeps its Position. The box
    // takes playback back only by starting the Context again.
    void spotifyTakenOver();
    // Whether the Context of the Card was taken over by another device.
    bool isTakenOver() const { return takenOver_; }

    // The box powers off: keeps the Position and stops the Player.
    void powerOff();

    // Whether a track is playing (not paused), or a Spotify Context is starting.
    bool isPlaying() const { return state_ == State::Playing || state_ == State::Starting; }
    // Whether a track is playing, starting or paused.
    bool hasTrack() const { return state_ != State::Stopped; }
    // How far the current track has played, 0..1000; 0 without a track.
    std::uint16_t progressPerMille() const;
    // The state and track; the Card's name is left for the caller.
    NowPlaying nowPlaying() const;
    // The Card whose Content is playing or paused.
    const CardUid& card() const { return cardUid_; }

private:
    enum class State { Stopped, Starting, Playing, Paused };
    enum class Source { SdFolder, Spotify };

    void placeSdFolder(const Card& card, const SdFolder& folder);
    void placeSpotifyContext(const Card& card, const SpotifyContext& context);
    // Lets go of what plays or is paused, keeping its Position if it plays,
    // before other Content of `next` source starts.
    void leave(Source next);
    void pause();
    void resume();
    void stop();
    void playTrack(std::size_t index, std::uint32_t offsetMs = 0);
    void playNextTrack();  // or stop when the Content has ended
    void contentEnded();
    Position position() const;

    SdFiles& sdFiles_;
    Player& player_;
    SpotifyReceiver* spotifyReceiver_;
    SpotifyWebApi* spotifyWebApi_;
    PositionKeeper positionKeeper_;
    State state_ = State::Stopped;
    Source source_ = Source::SdFolder;
    CardUid cardUid_;  // the Card whose Content is playing or paused
    std::string folderPath_;  // the SD Folder playing or paused
    std::vector<std::string> tracks_;  // full paths, in play order
    std::size_t trackIndex_ = 0;
    std::uint32_t playId_ = 0;   // of the track the Player was last told to play, or the last Spotify start
    bool trackFinished_ = false;  // the current track ended while paused
    bool removedWhileStarting_ = false;  // the Card came off before Spotify answered
    bool takenOver_ = false;  // the paused Context plays on another device now
    std::uint32_t elapsedMs_ = 0;   // of the current track, as last reported
    std::uint32_t durationMs_ = 0;  // of the current track, 0 = unknown
};

}  // namespace sanja
