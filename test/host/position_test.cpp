#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_playback.hpp"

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
    FakeStorage storage;
    std::unique_ptr<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {file("01 a.mp3"), file("02 b.mp3"), file("03 c.mp3")};
        sd.folders["/pippi"] = {file("Pippi 1.mp3"), file("Pippi 2.mp3")};
        powerOn();
    }

    void powerOn() {
        core = std::make_unique<BoxCore>(BoxCore::Ports{led, clock, sd, player, storage},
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
    void playerAt(std::uint32_t offsetMs) { handle(PositionUpdate{player.lastPlayId, offsetMs}); }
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

}  // namespace
}  // namespace sanja
