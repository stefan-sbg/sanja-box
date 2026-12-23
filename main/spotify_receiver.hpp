#pragma once

#include <cstdint>

#include "box_core/ports.hpp"

// What the firmware's Spotify receivers have in common beyond the core's
// port, so that the Web API adapter works with any of them: cspot on the
// box itself (cspot_receiver.hpp) or the Spotify Bridge
// (bridge_receiver.hpp). The build variant decides which one main.cpp wires.
class SpotifyReceiverAdapter : public sanja::SpotifyReceiver {
public:
    // The name the receiver has among the Child's Spotify Connect devices;
    // the Web API adapter finds it by this name.
    static constexpr const char* kDeviceName = "Sanja Box";

    // The core asked the Web API for this start; stop() calls it off again.
    virtual void startRequested(std::uint32_t playId) { (void)playId; }

    // The Web API is about to start this Context on the receiver. Called
    // from the Web API task right before the request to Spotify, and not
    // when the start fails earlier (no token, receiver not found). False:
    // the start is no longer wanted.
    virtual bool startingContext(const sanja::SpotifyStart& start) = 0;

    // Spotify has accepted this start: from now on the Context should be
    // heard. Called from the Web API task, before the core is told.
    virtual void contextStarted(std::uint32_t playId) { (void)playId; }
};
