#pragma once

#include "spotify_receiver.hpp"

// The SpotifyReceiver port for the Spotify Bridge (docs/adr/0005). The box
// pairs with a bridge (bridge_client.hpp), but the bridge sends no sound yet,
// so this is never ready: Spotify Cards flash red.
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
