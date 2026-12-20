#include <gtest/gtest.h>

#include <memory>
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
const CardUid kPippiUid{0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

// The Storage and the SD card outlive the core, so powerCycle() can start a
// fresh core on the same flash, as after switching the box off and on.
class CardPosition : public ::testing::Test {
protected:
    NullLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    std::unique_ptr<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {file("01 a.mp3"), file("02 b.mp3"), file("03 c.mp3")};
        sd.folders["/pippi"] = {file("Pippi 1.mp3"), file("Pippi 2.mp3")};
        powerOn();
    }

    void powerOn() {
        core = std::make_unique<BoxCore>(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                                         std::vector<Card>{Card{kBoboUid, "Bobo", SdFolder{"/bobo"}},
                                                           Card{kPippiUid, "Pippi", SdFolder{"/pippi"}}});
        core->handle(Booted{});
    }

    void powerCycle() {
        core.reset();
        player.commands.clear();
        powerOn();
    }

    void handle(const Event& event) { core->handle(event); }
    void trackEnds() { handle(TrackEnded{player.lastPlayId}); }
    void playerAt(std::uint32_t offsetMs) { handle(TrackProgress{player.lastPlayId, offsetMs, 0}); }
};

TEST_F(CardPosition, ACardPlacedAfterAPowerCycleContinuesWhereItWasRemoved) {
    handle(CardPlaced{kBoboUid});
    trackEnds();
    playerAt(42000);
    handle(CardRemoved{});

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/02 b.mp3 @42000"}));
}

TEST_F(CardPosition, AfterTheContentEndedTheCardStartsFromTheBeginning) {
    handle(CardPlaced{kBoboUid});
    playerAt(10000);
    handle(CardRemoved{});  // saves a Position in the first track
    handle(CardPlaced{kBoboUid});
    trackEnds();
    trackEnds();
    trackEnds();  // the Content ended
    handle(CardRemoved{});

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3"}));
}

TEST_F(CardPosition, WhilePlayingThePositionIsSavedEvery30Seconds) {
    handle(CardPlaced{kBoboUid});
    for (std::uint32_t ms = 500; ms <= 75000; ms += 500) playerAt(ms);

    powerCycle();  // with the Card still on the box, e.g. the battery was pulled
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3 @60500"}));
}

TEST_F(CardPosition, ANewTrackIsSavedWhenItStartsPlaying) {
    handle(CardPlaced{kBoboUid});
    for (std::uint32_t ms = 500; ms <= 20000; ms += 500) playerAt(ms);
    trackEnds();
    playerAt(500);

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/02 b.mp3 @500"}));
}

TEST_F(CardPosition, PositionsAreWrittenSparingly) {
    handle(CardPlaced{kBoboUid});
    const int writesBefore = storage.writes;

    for (std::uint32_t ms = 500; ms <= 10 * 60 * 1000; ms += 500) playerAt(ms);  // 10 minutes

    EXPECT_LE(storage.writes - writesBefore, 21);
}

TEST_F(CardPosition, SwitchingCardsWithoutARemovalKeepsThePreviousCardsPosition) {
    handle(CardPlaced{kBoboUid});
    playerAt(500);
    playerAt(12000);
    handle(CardPlaced{kPippiUid});  // the reader missed the removal

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3 @12000"}));
}

TEST_F(CardPosition, EachCardHasItsOwnPosition) {
    handle(CardPlaced{kBoboUid});
    trackEnds();
    playerAt(7000);
    handle(CardRemoved{});
    handle(CardPlaced{kPippiUid});
    playerAt(3000);
    handle(CardRemoved{});

    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands.back(), "play /bobo/02 b.mp3 @7000");
}

TEST_F(CardPosition, APositionBeyondTheFolderAfterFilesWereRemovedStartsFromTheBeginning) {
    handle(CardPlaced{kBoboUid});
    trackEnds();
    trackEnds();
    playerAt(9000);
    handle(CardRemoved{});
    sd.folders["/bobo"] = {file("01 a.mp3"), file("02 b.mp3")};

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3"}));
}

TEST_F(CardPosition, ATrackThatEndsJustAsTheCardIsRemovedContinuesWithTheNextTrackAfterAPowerCycle) {
    handle(CardPlaced{kBoboUid});
    playerAt(180000);
    handle(CardRemoved{});
    trackEnds();  // the Player finished the track before it got the pause

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/02 b.mp3"}));
}

TEST_F(CardPosition, ALastTrackThatEndsJustAsTheCardIsRemovedStartsTheContentFromTheBeginningAfterAPowerCycle) {
    handle(CardPlaced{kPippiUid});
    trackEnds();
    playerAt(60000);
    handle(CardRemoved{});
    trackEnds();

    powerCycle();
    handle(CardPlaced{kPippiUid});

    EXPECT_EQ(player.commands, (Commands{"play /pippi/Pippi 1.mp3"}));
}

TEST_F(CardPosition, ACardOnTheBoxAtBootStartsRightAwayAtItsPosition) {
    storage.savePosition(kBoboUid, Position{2, 33000});

    powerCycle();
    handle(CardPlaced{kBoboUid});  // the reader reports the Card it finds after boot

    EXPECT_EQ(player.commands, (Commands{"play /bobo/03 c.mp3 @33000"}));
}

TEST_F(CardPosition, AnUpdateAboutATrackThePlayerWasMovedAwayFromIsIgnored) {
    handle(CardPlaced{kBoboUid});
    const auto firstPlayId = player.lastPlayId;
    trackEnds();
    playerAt(4000);
    handle(TrackProgress{firstPlayId, 200000, 0});  // was already queued when the next track started
    handle(CardRemoved{});

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/02 b.mp3 @4000"}));
}

TEST_F(CardPosition, PausingWithThePlayPauseButtonSavesThePosition) {
    handle(CardPlaced{kBoboUid});
    playerAt(500);
    playerAt(8000);
    handle(ButtonPressed{Button::PlayPause});

    powerCycle();  // e.g. the box switches itself off later
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3 @8000"}));
}

TEST_F(CardPosition, NextSavesTheNewTrackOnceItPlays) {
    handle(CardPlaced{kBoboUid});
    playerAt(500);
    handle(ButtonPressed{Button::Next});
    playerAt(500);

    powerCycle();
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/02 b.mp3 @500"}));
}

}  // namespace
}  // namespace sanja
