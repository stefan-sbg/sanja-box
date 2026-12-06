#pragma once

#include <cstdint>
#include <string>

namespace sanja {

// What the box is doing, for the Web App's read-only "Jetzt" view.
struct NowPlaying {
    enum class State {
        Stopped,  // no Content playing or paused; the other fields are empty
        Playing,
        Paused,   // also after the Card was taken off
    };
    State state = State::Stopped;
    std::string cardName;            // the Card whose Content plays
    std::string trackName;           // the track's file name
    std::uint32_t trackNumber = 0;   // 1 = first track, in play order
    std::uint32_t trackCount = 0;
    std::uint32_t elapsedMs = 0;     // of the track, as the Player last reported
    std::uint32_t durationMs = 0;    // of the track, 0 while unknown
};

}  // namespace sanja
