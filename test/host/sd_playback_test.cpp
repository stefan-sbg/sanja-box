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
SdEntry folder(const std::string& name) { return SdEntry{name, true}; }

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};
const CardUid kPippiUid{0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
const CardUid kUnknownUid{0xDE, 0xAD, 0xBE, 0xEF};

class SdPlayback : public ::testing::Test {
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
                 {Card{kBoboUid, "Bobo Siebenschläfer", SdFolder{"/bobo"}},
                  Card{kPippiUid, "Pippi", SdFolder{"/pippi"}}}};

    void SetUp() override {
        sd.folders["/bobo"] = {file("01 Bobo wacht auf.mp3"), file("02 Bobo im Zoo.mp3")};
        sd.folders["/pippi"] = {file("Pippi 1.mp3")};
        core.handle(Booted{});
    }

    void trackEnds() { core.handle(TrackEnded{player.lastPlayId}); }
};

TEST_F(SdPlayback, PlacingAKnownCardPlaysTheFirstTrackOfItsFolder) {
    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3"}));
}

TEST_F(SdPlayback, TracksPlayInFileNameOrderNotInDirectoryOrder) {
    sd.folders["/bobo"] = {file("03 c.mp3"), file("01 a.mp3"), file("02 b.mp3")};
    core.handle(CardPlaced{kBoboUid});

    trackEnds();
    trackEnds();

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3", "play /bobo/02 b.mp3", "play /bobo/03 c.mp3"}));
}

TEST_F(SdPlayback, RemovingTheCardPauses) {
    core.handle(CardPlaced{kBoboUid});

    core.handle(CardRemoved{});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "pause"}));
}

// "Beim Abnehmen der Card: weiterspielen" in the Web App.
void keepPlayingWhenRemoved(BoxCore& core) {
    Settings settings = core.settings();
    settings.playback.pauseOnCardRemoved = false;
    ASSERT_EQ(core.updateSettings(settings), UpdateSettingsOutcome::Ok);
}

TEST_F(SdPlayback, RemovingTheCardKeepsPlayingWhenSetSo) {
    keepPlayingWhenRemoved(core);
    core.handle(CardPlaced{kBoboUid});

    core.handle(CardRemoved{});
    trackEnds();

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "play /bobo/02 Bobo im Zoo.mp3"}));
}

TEST_F(SdPlayback, WithoutTheCardPlayPauseStillPausesAndResumesWhenSetToKeepPlaying) {
    keepPlayingWhenRemoved(core);
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    core.handle(ButtonPressed{Button::PlayPause});
    core.handle(ButtonReleased{Button::PlayPause});
    core.handle(ButtonPressed{Button::PlayPause});
    core.handle(ButtonReleased{Button::PlayPause});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "pause", "resume"}));
}

TEST_F(SdPlayback, PlacingTheSameCardAgainKeepsPlayingAndAnotherSwitchesWhenSetToKeepPlaying) {
    keepPlayingWhenRemoved(core);
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kPippiUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "play /pippi/Pippi 1.mp3"}));
}

TEST_F(SdPlayback, PlacingTheSameCardAgainResumes) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "pause", "resume"}));
}

TEST_F(SdPlayback, TheSameCardReportedAgainWhilePlayingKeepsPlaying) {
    core.handle(CardPlaced{kBoboUid});

    core.handle(CardPlaced{kBoboUid});  // e.g. the reader missed the removal

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3"}));
}

TEST_F(SdPlayback, PlacingADifferentCardSwitchesToItsContent) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kPippiUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "pause", "play /pippi/Pippi 1.mp3"}));
}

TEST_F(SdPlayback, AfterSwitchingThePreviousCardStartsItsContentAgain) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kPippiUid});
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands.back(), "play /bobo/01 Bobo wacht auf.mp3");
}

TEST_F(SdPlayback, AnUnknownCardLeavesThePausedContentAlone) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kUnknownUid});
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3", "pause", "resume"}));
}

TEST_F(SdPlayback, ACardWithAnEmptyOrMissingFolderPlaysNothing) {
    sd.folders["/bobo"] = {file("cover.jpg")};
    sd.folders.erase("/pippi");

    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kPippiUid});
    core.handle(CardRemoved{});

    EXPECT_TRUE(player.commands.empty());
}

TEST_F(SdPlayback, AReportAboutATrackThePlayerWasMovedAwayFromIsIgnored) {
    core.handle(CardPlaced{kBoboUid});
    const auto boboPlayId = player.lastPlayId;
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kPippiUid});

    core.handle(TrackEnded{boboPlayId});  // was already queued when Pippi started

    EXPECT_EQ(player.commands.back(), "play /pippi/Pippi 1.mp3");
}

TEST_F(SdPlayback, ATrackThatEndsJustAsTheCardIsRemovedContinuesWithTheNextTrackWhenPlacedAgain) {
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});
    trackEnds();  // the Player finished the track before it got the pause

    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands,
              (Commands{"play /bobo/01 Bobo wacht auf.mp3", "pause", "play /bobo/02 Bobo im Zoo.mp3"}));
}

TEST_F(SdPlayback, PlaybackStopsWhenTheLastTrackEnds) {
    core.handle(CardPlaced{kBoboUid});
    trackEnds();

    trackEnds();

    EXPECT_EQ(player.commands,
              (Commands{"play /bobo/01 Bobo wacht auf.mp3", "play /bobo/02 Bobo im Zoo.mp3", "stop"}));
}

TEST_F(SdPlayback, RemovingTheCardAfterTheContentEndedDoesNothing) {
    core.handle(CardPlaced{kBoboUid});
    trackEnds();
    trackEnds();
    const auto commandsBefore = player.commands;

    core.handle(CardRemoved{});

    EXPECT_EQ(player.commands, commandsBefore);
}

TEST_F(SdPlayback, ACardPlacedAgainAfterItsContentEndedStartsFromTheFirstTrack) {
    core.handle(CardPlaced{kBoboUid});
    trackEnds();
    trackEnds();
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands.back(), "play /bobo/01 Bobo wacht auf.mp3");
}

TEST_F(SdPlayback, FileNameOrderIgnoresCaseAndComparesNumbersByValue) {
    sd.folders["/bobo"] = {file("b 10.mp3"), file("B 9.mp3"), file("a.mp3"), file("b 1.mp3")};
    core.handle(CardPlaced{kBoboUid});

    trackEnds();
    trackEnds();
    trackEnds();

    EXPECT_EQ(player.commands,
              (Commands{"play /bobo/a.mp3", "play /bobo/b 1.mp3", "play /bobo/B 9.mp3", "play /bobo/b 10.mp3"}));
}

TEST_F(SdPlayback, OnlyMp3FilesPlaySubfoldersAndOtherFilesAreIgnored) {
    sd.folders["/bobo"] = {
        folder("00 Bonus"),  file("00 cover.jpg"), file("._01 a.mp3"), file(".hidden.mp3"),
        file("01 a.MP3"),    file("02 b.mp3"),     file("notes.txt"),  folder("zz.mp3"),
    };
    core.handle(CardPlaced{kBoboUid});

    trackEnds();

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.MP3", "play /bobo/02 b.mp3"}));
}

}  // namespace
}  // namespace sanja
