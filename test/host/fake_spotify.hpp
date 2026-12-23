#pragma once

// Fakes for the Spotify playback ports: the box's Spotify Connect receiver
// (cspot) and the Spotify Web API, shared by the host tests.

#include <optional>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja::fakes {

// The receiver: records what the core told it, as readable strings.
class FakeSpotifyReceiver : public SpotifyReceiver {
public:
    bool isReady() const override { return ready; }
    bool isRegistered() const override { return registered; }
    bool canResume() const override { return resumable; }
    void registerDevice() override { commands.push_back("register"); }
    void pause() override { commands.push_back("pause"); }
    void resume() override { commands.push_back("resume"); }
    void next() override { skip("next"); }
    void previous() override { skip("previous"); }
    void restartTrack() override { skip("restart"); }
    void stop() override {
        commands.push_back("stop");
        if (isBridge) heard.reset();
    }

    std::optional<HeardTrack> heardTrack() const override { return heard; }
    bool skipsByItself() const override { return isBridge; }

    // As the Spotify Bridge's: heard is what heardTrack() says; a skip has
    // to be answered by the test, see goesTo() in spotify_skip_test.cpp.
    bool isBridge = false;
    std::optional<HeardTrack> heard;
    bool ready = true;
    bool registered = true;
    bool resumable = true;
    std::vector<std::string> commands;

private:
    void skip(const char* to) {
        commands.push_back(to);
        if (isBridge) heard.reset();
    }
};

// The Web API: records each start as "start <uri> #<track> @<ms>".
class FakeSpotifyWebApi : public SpotifyWebApi {
public:
    void startContext(const SpotifyStart& start) override {
        starts.push_back("start " + start.contextUri + " #" + std::to_string(start.from.trackIndex) + " @" +
                         std::to_string(start.from.offsetMs));
        lastPlayId = start.playId;
    }

    std::vector<std::string> starts;
    std::uint32_t lastPlayId = 0;
};

}  // namespace sanja::fakes
