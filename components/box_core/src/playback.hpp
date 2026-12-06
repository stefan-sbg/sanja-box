#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// Playback: plays the Content of the Card on the box through the Player,
// track by track.
class Playback {
public:
    Playback(SdFiles& sdFiles, Player& player) : sdFiles_(sdFiles), player_(player) {}

    void cardPlaced(const Card& card);
    void trackEnded(std::uint32_t playId);

private:
    void playTrack(std::size_t index);

    SdFiles& sdFiles_;
    Player& player_;
    std::vector<std::string> tracks_;  // full paths, in play order
    std::size_t trackIndex_ = 0;
    std::uint32_t playId_ = 0;
};

}  // namespace sanja
