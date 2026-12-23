#pragma once

#include <cstdint>
#include <variant>

#include "box_core/card.hpp"
#include "box_core/track_time.hpp"

namespace sanja {

// Inputs to the Box Core. Adapters turn hardware and player happenings into
// these events. Every event type stays trivially copyable so that the
// firmware can pass events through a FreeRTOS queue to the core task.

// The box has started (power-on or wake from deep sleep).
struct Booted {};

// The reader detected a Card on the box.
struct CardPlaced {
    CardUid uid;
};

// The Card was taken off the box.
struct CardRemoved {};

// Periodic tick so the core can run its timers (LED flashes, idle timer, ...).
struct TimeTick {};

// The Player finished the track it was told to play with this playId.
struct TrackEnded {
    std::uint32_t playId;
};

// The Child's playback buttons on the box.
enum class Button : std::uint8_t { Prev, PlayPause, Next };

// The Child pressed a button (reported once per press, debounced).
struct ButtonPressed {
    Button button;
};

// The Child let go of a button pressed before. Buttons held together form
// the Parents' combinations (setup access point, reset of the accounts).
// A release without a reported press (button held at boot) is harmless.
struct ButtonReleased {
    Button button;
};

// How far the Player has got in the track it was told to play with this
// playId. Reported now and then while the track plays. The duration is the
// Player's estimate of the track length, 0 while it does not know it yet.
struct TrackProgress {
    std::uint32_t playId;
    TrackTime time;
};

// The encoder was turned by this many detents; positive = clockwise = louder.
struct EncoderTurned {
    std::int16_t detents;
};

// Headphones were plugged in or pulled out.
struct HeadphonesPlugged {};
struct HeadphonesUnplugged {};


// The Wi-Fi adapter joined one of the saved networks.
struct NetworkConnected {};

// The Wi-Fi adapter could not join any saved network (none in range, wrong
// password, ...). It keeps trying in the background.
struct NetworkConnectFailed {};

// The connection to the joined network was lost.
struct NetworkDisconnected {};

// The encoder's push button went down / came up (debounced). The core tells
// a tap from a long press by the time in between. A release without a press
// (the button was held at boot, e.g. the press that woke the box) is ignored.
struct EncoderPressed {};
struct EncoderReleased {};

// The battery cell's voltage, measured now and then (resting or under load).
struct BatteryMeasured {
    std::uint16_t millivolts;
};

// The Spotify Web API started the Context on the box (SpotifyWebApi port).
struct SpotifyStarted {
    std::uint32_t playId;
};

// The Context could not be started: no device, Spotify refused or could not
// be reached.
struct SpotifyStartFailed {
    std::uint32_t playId;
};

// The Spotify Connect receiver plays this track of the Context (0 = first,
// in the Context's order), this far in; reported when a track starts and
// now and then while it plays. The duration is 0 while unknown.
struct SpotifyTrackPlaying {
    std::uint32_t trackIndex;
    TrackTime time;
};

// The receiver played the Context's last track to its end.
struct SpotifyContextEnded {};

// Another device took over the Child's Spotify Account: the receiver has
// stopped playing on the box and let go of the Context. playId: the start it is
// about, so that it counts even if it overtakes SpotifyStarted and never hits a
// later one; 0 if the receiver does not know: then whatever plays or is paused.
struct SpotifyTakenOver {
    std::uint32_t playId = 0;
};

// The Context should be playing, but nothing has been heard of it for 10 s,
// whatever the cause: it never began, the Spotify Bridge or the link to it is
// gone, or it stays silent. Neither a pause nor the end of the Context.
struct SpotifySoundStayedAway {};

using Event = std::variant<Booted, CardPlaced, CardRemoved, TimeTick, TrackEnded, ButtonPressed, ButtonReleased,
                           TrackProgress, EncoderTurned, HeadphonesPlugged, HeadphonesUnplugged, NetworkConnected,
                           NetworkConnectFailed, NetworkDisconnected, EncoderPressed, EncoderReleased,
                           BatteryMeasured, SpotifyStarted, SpotifyStartFailed, SpotifyTrackPlaying,
                           SpotifyContextEnded, SpotifyTakenOver, SpotifySoundStayedAway>;

}  // namespace sanja
