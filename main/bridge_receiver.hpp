#pragma once

#include <cstdint>
#include <mutex>
#include <optional>

#include <esp_err.h>

#include "box_core/events.hpp"
#include "bridge_client.hpp"
#include "bridge_sound.hpp"
#include "spotify_receiver.hpp"

// The SpotifyReceiver port for the Spotify Bridge (docs/adr/0005): Soloist on
// the bridge is the Spotify Connect device that the Web API starts a Context
// on, and its sound comes over the link. The bridge is told what to expect
// right before the start, so that it forwards nothing else. Everything is
// reported as it is heard on the box.
class BridgeReceiver : public SpotifyReceiverAdapter {
public:
    using EventSink = void (*)(const sanja::Event& event);

    BridgeReceiver(BridgeClient& client, BridgeSound& sound) : client_(client), sound_(sound) {}

    // Something was heard (BridgeSound's listener).
    void heard(const sanja::SoundMarker& marker, EventSink sink);

    // Nothing was heard for 10 s although it should have been (BridgeSound's
    // other listener).
    void soundStaysAway(EventSink sink) { sink(sanja::SpotifySoundStayedAway{}); }

    void startRequested(std::uint32_t playId) override;
    bool startingContext(const sanja::SpotifyStart& start) override;

    void contextStarted(std::uint32_t playId) override;

    bool isReady() const override { return client_.status() == sanja::BridgeConnection::Ready; }
    // The bridge logs in by itself.
    bool isRegistered() const override { return isReady(); }
    void registerDevice() override {}
    bool canResume() const override { return sound_.canResume(); }
    void pause() override { sound_.pause(); }
    void resume() override { sound_.resume(); }
    std::optional<sanja::HeardTrack> heardTrack() const override;
    bool skipsByItself() const override { return true; }
    void next() override { skip("next"); }
    void previous() override { skip("previous"); }
    void restartTrack() override { skip("restart"); }
    void stop() override;

private:
    void skip(const char* to);

    BridgeClient& client_;
    BridgeSound& sound_;
    std::mutex mutex_;  // from the check of wantedPlayId_ until the stream has started
    std::uint32_t wantedPlayId_ = 0;  // the start that is still wanted; 0: none
    std::uint32_t startedPlayId_ = 0;  // the last one the bridge was asked for
};
