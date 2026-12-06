#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "box_core/card.hpp"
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
    void positionUpdate(std::uint32_t playId, std::uint32_t offsetMs);

private:
    enum class State { Stopped, Playing, Paused };

    void playTrack(std::size_t index, std::uint32_t offsetMs = 0);
    void playNextTrack();  // or stop when the Content has ended
    Position position() const;

    SdFiles& sdFiles_;
    Player& player_;
    PositionKeeper positionKeeper_;
    State state_ = State::Stopped;
    CardUid cardUid_;  // the Card whose Content is playing or paused
    std::vector<std::string> tracks_;  // full paths, in play order
    std::size_t trackIndex_ = 0;
    std::uint32_t offsetMs_ = 0;  // within the current track, as last reported
    std::uint32_t playId_ = 0;   // of the track the Player was last told to play
    bool trackFinished_ = false;  // the current track ended while paused
};

}  // namespace sanja
