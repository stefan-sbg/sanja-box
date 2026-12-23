// Next and Prev in a Spotify Context through the Spotify Bridge: the box goes
// by what is heard, and the bridge says where a skip goes before its sound.

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fake_spotify.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;
using Commands = std::vector<std::string>;

const CardUid kUid{0x04, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56};
const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

class SpotifySkip : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    FakeSpotifyAccounts accounts;
    FakeSpotifyReceiver receiver;
    FakeSpotifyWebApi webApi;
    std::unique_ptr<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {SdEntry{"01.mp3", false}};
        storage.networks = {WifiNetwork{"Zuhause", "geheim123"}};
        storage.spotify = SpotifyConnection{"0123456789abcdef0123456789abcdef", "refresh-abc"};
        receiver.isBridge = true;
        BoxCore::Ports ports{led, clock, sd, player, audio, storage, network, crypto, nullptr,
                             SpotifyPorts{accounts, receiver, webApi}};
        core = std::make_unique<BoxCore>(
            ports, std::vector<Card>{Card{kUid, "Lieder", SpotifyContext{"spotify:playlist:37i9dQZF1DX0XUsuxWHRQd"}},
                                     Card{kBoboUid, "Bobo", SdFolder{"/bobo"}}});
        handle(Booted{});
        handle(NetworkConnected{});
        handle(CardPlaced{kUid});
        handle(SpotifyStarted{webApi.lastPlayId});
    }

    void handle(const Event& event) { core->handle(event); }
    void press(Button button) {
        handle(ButtonPressed{button});
        handle(ButtonReleased{button});
    }
    // The box has heard this much of the Track, but only reported so much.
    void hears(std::uint32_t index, std::uint32_t reportedMs, std::uint32_t heardMs) {
        receiver.heard = HeardTrack{index, TrackTime{reportedMs, 180000}};
        handle(SpotifyTrackPlaying{index, TrackTime{reportedMs, 180000}});
        receiver.heard->time.elapsedMs = heardMs;
    }
    // The bridge says where the skip goes.
    void goesTo(std::uint32_t index, std::uint32_t offsetMs = 0) { hears(index, offsetMs, offsetMs); }
    Position saved() { return storage.positions[FakeStorage::key(kUid)]; }
};

TEST_F(SpotifySkip, PrevGoesByWhatWasHeardNotByTheLastReport) {
    hears(2, 2900, 3100);
    press(Button::Prev);
    goesTo(2);
    hears(2, 2500, 2999);
    press(Button::Prev);
    EXPECT_EQ(receiver.commands, (Commands{"restart", "previous"}));
}

TEST_F(SpotifySkip, SkippingWhilePausedDoesNotLetTheOldTrackSoundFirst) {
    hears(2, 2500, 3300);
    press(Button::PlayPause);
    press(Button::Prev);
    EXPECT_EQ(receiver.commands, (Commands{"pause", "restart"}));
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

TEST_F(SpotifySkip, QuickPressesCountFromWhereTheLastOneGoes) {
    hears(0, 50000, 50000);
    press(Button::Next);
    EXPECT_EQ(core->nowPlaying().trackNumber, 2u);
    EXPECT_EQ(core->nowPlaying().time.elapsedMs, 0u);
    press(Button::Prev);  // to the Track before, although nothing of this one was heard
    EXPECT_EQ(receiver.commands, (Commands{"next", "previous"}));
    EXPECT_EQ(core->nowPlaying().trackNumber, 1u);
}

TEST_F(SpotifySkip, LateReportOfTheOldTrackDoesNotCount) {
    hears(4, 50000, 50000);
    press(Button::Next);
    handle(SpotifyTrackPlaying{4, TrackTime{50500, 180000}});  // was still in the queue
    handle(SpotifyContextEnded{});                             // this too
    EXPECT_EQ(core->nowPlaying().trackNumber, 6u);
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
    press(Button::Prev);
    EXPECT_EQ(receiver.commands.back(), "previous");
}

TEST_F(SpotifySkip, PositionIsWhereTheSkipGoesOnceThatIsKnown) {
    hears(4, 50000, 50400);
    press(Button::Next);
    handle(CardRemoved{});
    // Track 5 may not exist, and a Card that starts there would never play.
    EXPECT_EQ(saved(), (Position{4, 50400}));
    goesTo(5);
    EXPECT_EQ(saved(), (Position{5, 0}));
}

TEST_F(SpotifySkip, NextOnTheLastTrackKeepsTrackAndPosition) {
    hears(7, 61000, 61300);
    press(Button::Next);
    goesTo(7, 61300);
    EXPECT_EQ(core->nowPlaying().trackNumber, 8u);
    press(Button::Prev);
    EXPECT_EQ(receiver.commands, (Commands{"next", "restart"}));
}

TEST_F(SpotifySkip, SkipThatIsImpossibleChangesNothing) {
    // The link is gone: the receiver goes on with what it has.
    hears(4, 50000, 50000);
    press(Button::Next);
    receiver.heard = HeardTrack{4, TrackTime{50400, 180000}};
    handle(SpotifyContextEnded{});
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Stopped);
}

TEST_F(SpotifySkip, OtherCardAfterASkipHasItsOwnPosition) {
    hears(4, 50000, 50000);
    press(Button::Next);
    handle(CardRemoved{});
    handle(CardPlaced{kBoboUid});
    handle(TrackProgress{player.lastPlayId, TrackTime{7000, 60000}});
    handle(CardRemoved{});
    EXPECT_EQ(saved(), (Position{4, 50000}));
    EXPECT_EQ(storage.positions[FakeStorage::key(kBoboUid)], (Position{0, 7000}));
}

TEST_F(SpotifySkip, PausingKeepsExactlyWhatWasHeard) {
    hears(1, 10000, 10480);
    handle(CardRemoved{});
    EXPECT_EQ(saved(), (Position{1, 10480}));
}

// --- A skip that never sounds ---

TEST_F(SpotifySkip, SkipThatNeverSoundsPausesWhereItWasToGo) {
    hears(2, 50000, 50000);
    press(Button::Next);
    goesTo(3);

    handle(SpotifySoundStayedAway{});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Paused);
    EXPECT_EQ(core->nowPlaying().trackNumber, 4u);
    EXPECT_EQ(saved(), (Position{3, 0}));
    press(Button::PlayPause);
    EXPECT_NE(webApi.starts.back().find(" #3 @0"), std::string::npos) << webApi.starts.back();
}

TEST_F(SpotifySkip, SkipThatNeverSoundsAndGoesNobodyKnowsWherePausesWhereItWasBefore) {
    hears(2, 50000, 50200);
    press(Button::Next);

    handle(SpotifySoundStayedAway{});

    EXPECT_EQ(core->nowPlaying().trackNumber, 3u);
    EXPECT_EQ(core->nowPlaying().time.elapsedMs, 50200u);
    EXPECT_EQ(saved(), (Position{2, 50200}));
    for (int attempt = 0; attempt < 2; ++attempt) {
        press(Button::PlayPause);
        EXPECT_NE(webApi.starts.back().find(" #2 @50200"), std::string::npos) << webApi.starts.back();
        handle(SpotifyStartFailed{webApi.lastPlayId});
        EXPECT_EQ(saved(), (Position{2, 50200}));
    }
    press(Button::PlayPause);
    handle(SpotifyStarted{webApi.lastPlayId});
    hears(2, 50700, 50700);
    press(Button::PlayPause);
    EXPECT_EQ(saved(), (Position{2, 50700}));
}

TEST_F(SpotifySkip, SkipLostWhilePausedStartsWhereItWasBefore) {
    hears(2, 50000, 50200);
    press(Button::Next);
    press(Button::PlayPause);
    receiver.resumable = false;

    press(Button::PlayPause);

    EXPECT_NE(webApi.starts.back().find(" #2 @50200"), std::string::npos) << webApi.starts.back();
    EXPECT_EQ(core->nowPlaying().trackNumber, 3u);
}

TEST_F(SpotifySkip, SoundThatStaysAwayKeepsWhatWasHeardToTheMillisecond) {
    hears(2, 50000, 50400);

    handle(SpotifySoundStayedAway{});

    EXPECT_EQ(saved(), (Position{2, 50400}));
}

}  // namespace
}  // namespace sanja
