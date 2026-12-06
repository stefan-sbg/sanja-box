// What the box is doing, for the Web App's "Jetzt" view.

#include <gtest/gtest.h>

#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;
using State = NowPlaying::State;

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3};
const CardUid kUnknownUid{0x04, 0x00, 0x00, 0x01};

class NowPlayingView : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    BoxCore core{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                 {Card{kBoboUid, "Bobo Siebenschläfer", SdFolder{"/Bobo"}}}};

    void SetUp() override {
        sd.folders["/Bobo"] = {SdEntry{"02 Ende.mp3", false}, SdEntry{"01 Anfang.mp3", false}};
        core.handle(Booted{});
    }
};

TEST_F(NowPlayingView, NothingPlaysOnAFreshBox) {
    const NowPlaying now = core.nowPlaying();

    EXPECT_EQ(now.state, State::Stopped);
    EXPECT_EQ(now.cardName, "");
    EXPECT_EQ(now.trackName, "");
}

TEST_F(NowPlayingView, ShowsTheCardAndTrackThatPlay) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(TrackProgress{player.lastPlayId, 42'000, 180'000});

    const NowPlaying now = core.nowPlaying();

    EXPECT_EQ(now.state, State::Playing);
    EXPECT_EQ(now.cardName, "Bobo Siebenschläfer");
    EXPECT_EQ(now.trackName, "01 Anfang.mp3");
    EXPECT_EQ(now.trackNumber, 1u);
    EXPECT_EQ(now.trackCount, 2u);
    EXPECT_EQ(now.time.elapsedMs, 42'000u);
    EXPECT_EQ(now.time.durationMs, 180'000u);
}

TEST_F(NowPlayingView, FollowsTheNextTrack) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(TrackEnded{player.lastPlayId});

    const NowPlaying now = core.nowPlaying();

    EXPECT_EQ(now.trackName, "02 Ende.mp3");
    EXPECT_EQ(now.trackNumber, 2u);
}

TEST_F(NowPlayingView, ARemovedCardShowsAsPaused) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    const NowPlaying now = core.nowPlaying();

    EXPECT_EQ(now.state, State::Paused);
    EXPECT_EQ(now.cardName, "Bobo Siebenschläfer");
}

TEST_F(NowPlayingView, AnUnknownCardChangesNothing) {
    core.handle(CardPlaced{kUnknownUid});

    EXPECT_EQ(core.nowPlaying().state, State::Stopped);
}

TEST_F(NowPlayingView, NothingPlaysOnceTheContentEnded) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(TrackEnded{player.lastPlayId});
    core.handle(TrackEnded{player.lastPlayId});

    const NowPlaying now = core.nowPlaying();

    EXPECT_EQ(now.state, State::Stopped);
    EXPECT_EQ(now.cardName, "");
}

TEST_F(NowPlayingView, TheBatteryLevelIsKnownOnceMeasured) {
    EXPECT_EQ(core.batteryPercent(), std::nullopt);

    core.handle(BatteryMeasured{3300});

    EXPECT_EQ(core.batteryPercent(), 70);  // LiFePO4 curve point
}

}  // namespace
}  // namespace sanja
