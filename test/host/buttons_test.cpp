#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

class NullLed : public LedPort {
public:
    void show(LedPattern) override {}
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

using Commands = std::vector<std::string>;

SdEntry file(const std::string& name) { return SdEntry{name, false}; }

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

class Buttons : public ::testing::Test {
protected:
    NullLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    BoxCore core{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                 {Card{kBoboUid, "Bobo", SdFolder{"/bobo"}}}};

    void SetUp() override {
        sd.folders["/bobo"] = {file("1.mp3"), file("2.mp3"), file("3.mp3")};
        core.handle(Booted{});
    }

    // A press and its release, as the buttons report a short press.
    void press(Button button) {
        core.handle(ButtonPressed{button});
        core.handle(ButtonReleased{button});
    }
    void played(std::uint32_t elapsedMs) { core.handle(TrackProgress{player.lastPlayId, elapsedMs, 60000}); }

    // Places Bobo and lets it play into its second track.
    void playSecondTrack() {
        core.handle(CardPlaced{kBoboUid});
        core.handle(TrackEnded{player.lastPlayId});
        player.commands.clear();
    }
};

TEST_F(Buttons, PlayPausePausesPlayback) {
    core.handle(CardPlaced{kBoboUid});

    press(Button::PlayPause);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3", "pause"}));
}

TEST_F(Buttons, PlayPauseResumesPausedPlayback) {
    core.handle(CardPlaced{kBoboUid});
    press(Button::PlayPause);

    press(Button::PlayPause);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3", "pause", "resume"}));
}

TEST_F(Buttons, PlayPauseResumesAfterTheCardWasRemoved) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    press(Button::PlayPause);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3", "pause", "resume"}));
}

TEST_F(Buttons, PlayPauseDoesNothingWhenNothingPlays) {
    press(Button::PlayPause);

    EXPECT_TRUE(player.commands.empty());
}

TEST_F(Buttons, NextSkipsToTheNextTrack) {
    core.handle(CardPlaced{kBoboUid});

    press(Button::Next);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3", "play /bobo/2.mp3"}));
}

TEST_F(Buttons, NextWhilePausedPlaysTheNextTrack) {
    core.handle(CardPlaced{kBoboUid});
    press(Button::PlayPause);

    press(Button::Next);

    EXPECT_EQ(player.commands.back(), "play /bobo/2.mp3");
}

TEST_F(Buttons, NextOnTheLastTrackKeepsItPlaying) {
    playSecondTrack();
    core.handle(TrackEnded{player.lastPlayId});
    player.commands.clear();

    press(Button::Next);

    EXPECT_TRUE(player.commands.empty());
}

TEST_F(Buttons, NextDoesNothingWhenNothingPlays) {
    press(Button::Next);

    EXPECT_TRUE(player.commands.empty());
}

TEST_F(Buttons, TheSkippedTrackReportingItsEndLateDoesNotSkipAgain) {
    core.handle(CardPlaced{kBoboUid});
    const auto firstPlayId = player.lastPlayId;
    press(Button::Next);

    core.handle(TrackEnded{firstPlayId});

    EXPECT_EQ(player.commands.back(), "play /bobo/2.mp3");
}

TEST_F(Buttons, PrevRestartsTheCurrentTrackWhenMoreThanThreeSecondsHavePlayed) {
    playSecondTrack();
    played(3001);

    press(Button::Prev);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/2.mp3"}));
}

TEST_F(Buttons, PrevGoesToThePreviousTrackWithinTheFirstThreeSeconds) {
    playSecondTrack();
    played(3000);

    press(Button::Prev);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3"}));
}

TEST_F(Buttons, PrevRightAfterATrackStartedGoesToThePreviousTrack) {
    playSecondTrack();

    press(Button::Prev);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3"}));
}

TEST_F(Buttons, PrevTwiceQuicklyGoesBackTwoTracks) {
    playSecondTrack();
    core.handle(TrackEnded{player.lastPlayId});
    played(10000);

    press(Button::Prev);  // restarts track 3
    press(Button::Prev);  // within its first 3 s: back to track 2

    EXPECT_EQ(player.commands.back(), "play /bobo/2.mp3");
}

TEST_F(Buttons, PrevOnTheFirstTrackRestartsIt) {
    core.handle(CardPlaced{kBoboUid});

    press(Button::Prev);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/1.mp3", "play /bobo/1.mp3"}));
}

TEST_F(Buttons, ProgressOfATrackThePlayerWasMovedAwayFromIsIgnored) {
    playSecondTrack();
    const auto secondPlayId = player.lastPlayId;
    press(Button::Next);

    core.handle(TrackProgress{secondPlayId, 50000, 60000});  // was queued before the skip
    press(Button::Prev);

    EXPECT_EQ(player.commands.back(), "play /bobo/2.mp3");
}

TEST_F(Buttons, PrevWhilePausedUsesWhereTheTrackWasPaused) {
    playSecondTrack();
    played(20000);
    press(Button::PlayPause);

    press(Button::Prev);

    EXPECT_EQ(player.commands.back(), "play /bobo/2.mp3");
}

TEST_F(Buttons, PrevDoesNothingWhenNothingPlays) {
    press(Button::Prev);

    EXPECT_TRUE(player.commands.empty());
}

}  // namespace
}  // namespace sanja
