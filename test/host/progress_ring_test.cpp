#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

// Remembers what the ring shows: the pattern and the progress level.
class FakeLed : public LedPort {
public:
    void show(LedPattern pattern) override { current = pattern; }
    void setProgress(std::uint16_t perMille) override { levels.push_back(perMille); }
    std::uint16_t level() const { return levels.empty() ? 0 : levels.back(); }

    LedPattern current = LedPattern::Off;
    std::vector<std::uint16_t> levels;
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

SdEntry file(const std::string& name) { return SdEntry{name, false}; }

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

class ProgressRing : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    fakes::FakeStorage storage;
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    BoxCore core{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                 {Card{kBoboUid, "Bobo", SdFolder{"/bobo"}}}};

    void SetUp() override {
        sd.folders["/bobo"] = {file("1.mp3"), file("2.mp3")};
        core.handle(Booted{});
        advance(5000);
    }

    void advance(std::uint32_t ms) {
        clock.now += ms;
        core.handle(TimeTick{});
    }

    void played(std::uint32_t elapsedMs, std::uint32_t durationMs) {
        core.handle(TrackProgress{player.lastPlayId, elapsedMs, durationMs});
    }

    // Places Bobo and waits until the Card flash is over.
    void startBobo() {
        core.handle(CardPlaced{kBoboUid});
        advance(1000);
    }
};

TEST_F(ProgressRing, APlayingCardShowsTheTrackProgressAfterItsFlash) {
    startBobo();

    EXPECT_EQ(led.current, LedPattern::Progress);
    EXPECT_EQ(led.level(), 0);
}

TEST_F(ProgressRing, TheRingFillsAsTheTrackPlays) {
    startBobo();

    played(15000, 60000);
    EXPECT_EQ(led.level(), 250);

    played(45000, 60000);
    EXPECT_EQ(led.level(), 750);
}

TEST_F(ProgressRing, TheRingFillsForAudiobookTracksLongerThanAnHour) {
    startBobo();

    played(90 * 60000, 120 * 60000);

    EXPECT_EQ(led.level(), 750);
}

TEST_F(ProgressRing, TheRingIsFullAtTheEndOfTheTrack) {
    startBobo();

    played(61000, 60000);  // the Player's length estimate was a little short

    EXPECT_EQ(led.level(), 1000);
}

TEST_F(ProgressRing, TheRingStaysEmptyWhileTheTrackLengthIsUnknown) {
    startBobo();

    played(5000, 0);

    EXPECT_EQ(led.level(), 0);
}

TEST_F(ProgressRing, TheRingStartsEmptyAgainForTheNextTrack) {
    startBobo();
    played(59000, 60000);

    core.handle(TrackEnded{player.lastPlayId});

    EXPECT_EQ(led.current, LedPattern::Progress);
    EXPECT_EQ(led.level(), 0);
}

TEST_F(ProgressRing, APausedTrackKeepsShowingHowFarItPlayed) {
    startBobo();
    played(30000, 60000);

    core.handle(ButtonPressed{Button::PlayPause});

    EXPECT_EQ(led.current, LedPattern::Progress);
    EXPECT_EQ(led.level(), 500);
}

TEST_F(ProgressRing, TheRingShowsIdleWhenTheContentHasEnded) {
    startBobo();
    core.handle(TrackEnded{player.lastPlayId});

    core.handle(TrackEnded{player.lastPlayId});

    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(ProgressRing, ACardFlashIsShownOverTheProgressAndThenTheProgressReturns) {
    startBobo();
    played(30000, 60000);
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kBoboUid});
    EXPECT_EQ(led.current, LedPattern::KnownCard);

    advance(600);
    EXPECT_EQ(led.current, LedPattern::Progress);
    EXPECT_EQ(led.level(), 500);
}

TEST_F(ProgressRing, TheLedPortIsToldTheLevelOnlyWhenItChanges) {
    startBobo();

    played(30000, 60000);
    played(30010, 60000);  // still 500 per mille
    advance(20);

    EXPECT_EQ(led.levels, (std::vector<std::uint16_t>{0, 500}));
}

}  // namespace
}  // namespace sanja
