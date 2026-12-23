#pragma once

#include "spotify_receiver.hpp"

// The SpotifyReceiver port for the Spotify Bridge (docs/adr/0005). There is
// no link to a bridge yet, so it is never ready: Spotify Cards flash red.
class BridgeReceiver : public SpotifyReceiverAdapter {
public:
    void startingContext(const sanja::SpotifyStart&) override {}

    bool isReady() const override { return false; }
    bool isRegistered() const override { return false; }
    void registerDevice() override {}
    void pause() override {}
    void resume() override {}
    void next() override {}
    void previous() override {}
    void restartTrack() override {}
    void stop() override {}
};
