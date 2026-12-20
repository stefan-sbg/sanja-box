#pragma once

#include <cstdint>
#include <string>

#include "box_core/track_time.hpp"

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
    TrackTime time;                  // of the track, as last reported
};

}  // namespace sanja
