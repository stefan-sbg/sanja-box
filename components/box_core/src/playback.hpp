#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/now_playing.hpp"
#include "box_core/ports.hpp"
#include "box_core/track_time.hpp"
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
          positionKeeper_(storage),
          sdSource_(*this),
          spotifySource_(*this) {}
    Playback(const Playback&) = delete;
    Playback& operator=(const Playback&) = delete;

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
    void trackProgress(std::uint32_t playId, TrackTime time);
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
    void spotifyTrackPlaying(std::uint32_t trackIndex, TrackTime time);
    void spotifyContextEnded();
    // Another device took over the Child's Spotify Account: a Context
    // playing or paused on the box pauses and keeps its Position. The box
    // takes playback back only by starting the Context again.
    // playId: the start this is about; 0: whatever plays or is paused.
    void spotifyTakenOver(std::uint32_t playId);
    // The Context should sound but has not for too long: it pauses, keeps its
    // Position, and does not go on by itself. True if it was still wanted.
    bool spotifySoundStayedAway();
    // A paused Context that cannot simply be resumed: Play and its Card start
    // it again, at its Position; Next and Prev do nothing. The caller first
    // checks whether the box is ready for Spotify, as for cardPlaced().
    bool mustStartAgain() const;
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

    // Where the tracks of the Content play: what differs between an SD
    // Folder (the Player) and a Spotify Context (the receiver).
    class Source {
    public:
        virtual ~Source() = default;
        virtual void pause() = 0;
        virtual void resume() = 0;
        virtual void stop() = 0;
        virtual void next() = 0;
        // restart: the current track from its beginning, else the previous one.
        virtual void previous(bool restart) = 0;
        // Whether it must let go before other Content of the same Source
        // starts (the Player simply plays the next track).
        virtual bool stopsBeforeOtherContent() const = 0;
    };
    class SdFolderSource : public Source {
    public:
        explicit SdFolderSource(Playback& playback) : p_(playback) {}
        void pause() override;
        void resume() override;
        void stop() override;
        void next() override;
        void previous(bool restart) override;
        bool stopsBeforeOtherContent() const override { return false; }

    private:
        Playback& p_;
    };
    class SpotifySource : public Source {
    public:
        explicit SpotifySource(Playback& playback) : p_(playback) {}
        void pause() override;
        void resume() override;
        void stop() override;
        void next() override;
        void previous(bool restart) override;
        bool stopsBeforeOtherContent() const override { return true; }

    private:
        Playback& p_;
    };

    void placeSdFolder(const Card& card, const SdFolder& folder);
    void placeSpotifyContext(const Card& card, const SpotifyContext& context);
    // Starts the Context of the current Card through the Web API.
    void startContext(const Position& from);
    // Lets go of what plays or is paused, keeping its Position if it plays,
    // before other Content from `next` starts.
    void leave(Source& next);
    // A track is playing or paused (not stopped, not starting).
    bool hasActiveTrack() const { return state_ == State::Playing || state_ == State::Paused; }
    // An event of this source is about the Content playing or paused.
    bool from(const Source& source) const { return source_ == &source && hasActiveTrack(); }
    void pause();
    void resume() { source_->resume(); }
    void playTrack(std::size_t index, std::uint32_t offsetMs = 0);
    void playNextTrack();  // or stop when the Content has ended
    void contentEnded();
    Position position();  // to keep
    // Takes over what the receiver hears at this moment; false if it does
    // not know.
    bool hear();
    // What is shown and kept is the Position again, also during a skip that
    // nobody knows where it goes: it will not get there any more.
    void returnToPosition();
    // The receiver skips by itself and this is where it should go.
    void skipTo(std::size_t trackIndex);

    SdFiles& sdFiles_;
    Player& player_;
    SpotifyReceiver* spotifyReceiver_;
    SpotifyWebApi* spotifyWebApi_;
    PositionKeeper positionKeeper_;
    SdFolderSource sdSource_;
    SpotifySource spotifySource_;
    Source* source_ = &sdSource_;
    State state_ = State::Stopped;
    CardUid cardUid_;  // the Card whose Content is playing or paused
    std::string contextUri_;  // the Spotify Context starting, playing or paused
    std::string folderPath_;  // the SD Folder playing or paused
    std::vector<std::string> tracks_;  // full paths, in play order; empty for a Spotify Context
    std::size_t trackIndex_ = 0;
    std::uint32_t playId_ = 0;   // of the track the Player was last told to play, or the last Spotify start
    bool trackFinished_ = false;  // the current track ended while paused
    bool removedWhileStarting_ = false;  // the Card came off before Spotify answered
    bool endedWhileStarting_ = false;  // the Context ran out before Spotify answered
    bool interrupted_ = false;  // paused because the sound stayed away: the receiver has let go of the Context
    bool startingAgain_ = false;  // the start of an interrupted Context: if it fails, it stays paused
    bool takenOverWhileStarting_ = false;  // before Spotify answered
    bool takenOver_ = false;  // the paused Context plays on another device now
    // During a skip in a Spotify Context: the Position until it is known where
    // it goes. There may be no next track, and nothing could start there.
    std::optional<Position> beforeSkip_;
    TrackTime time_;  // of the current track, as last reported
};

}  // namespace sanja
