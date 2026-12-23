#include <gtest/gtest.h>

#include <ostream>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {

void PrintTo(LedPattern pattern, std::ostream* os) {
    switch (pattern) {
        case LedPattern::Off: *os << "Off"; return;
        case LedPattern::Boot: *os << "Boot"; return;
        case LedPattern::Idle: *os << "Idle"; return;
        case LedPattern::KnownCard: *os << "KnownCard"; return;
        case LedPattern::UnknownCard: *os << "UnknownCard"; return;
        case LedPattern::CannotPlay: *os << "CannotPlay"; return;
        case LedPattern::Progress: *os << "Progress"; return;
        case LedPattern::Volume: *os << "Volume"; return;
        case LedPattern::Acknowledge: *os << "Acknowledge"; return;
        case LedPattern::Battery: *os << "Battery"; return;
        case LedPattern::BatteryLow: *os << "BatteryLow"; return;
        case LedPattern::TakenOver: *os << "TakenOver"; return;
        case LedPattern::Waiting: *os << "Waiting"; return;
    }
}

namespace {

class FakeLed : public LedPort {
public:
    void show(LedPattern pattern) override { shown.push_back(pattern); }
    LedPattern current() const { return shown.empty() ? LedPattern::Off : shown.back(); }
    std::vector<LedPattern> shown;
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

const CardUid kKnownUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};
const CardUid kUnknownUid{0xDE, 0xAD, 0xBE, 0xEF};

class CardFeedback : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    BoxCore core{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                 {Card{kKnownUid, "Bobo Siebenschläfer", SdFolder{"/bobo"}}}};

    void advance(std::uint32_t ms) {
        clock.now += ms;
        core.handle(TimeTick{});
    }

    void bootAndSettle() {
        core.handle(Booted{});
        advance(5000);
    }
};

TEST_F(CardFeedback, BootShowsBootAnimation) {
    core.handle(Booted{});

    EXPECT_EQ(led.current(), LedPattern::Boot);
}

TEST_F(CardFeedback, BootAnimationEndsInIdleAfterOneAndAHalfSeconds) {
    core.handle(Booted{});

    advance(1499);
    EXPECT_EQ(led.current(), LedPattern::Boot);

    advance(1);
    EXPECT_EQ(led.current(), LedPattern::Idle);
}

TEST_F(CardFeedback, KnownCardFlashesGreen) {
    bootAndSettle();

    core.handle(CardPlaced{kKnownUid});

    EXPECT_EQ(led.current(), LedPattern::KnownCard);
}

TEST_F(CardFeedback, UnknownCardFlashesRed) {
    bootAndSettle();

    core.handle(CardPlaced{kUnknownUid});

    EXPECT_EQ(led.current(), LedPattern::UnknownCard);
}

TEST_F(CardFeedback, FlashIsShortAndReturnsToIdle) {
    bootAndSettle();
    core.handle(CardPlaced{kUnknownUid});

    advance(599);
    EXPECT_EQ(led.current(), LedPattern::UnknownCard);

    advance(1);
    EXPECT_EQ(led.current(), LedPattern::Idle);
}

TEST_F(CardFeedback, CardPlacedDuringBootAnimationFlashesAndThenShowsIdle) {
    core.handle(Booted{});
    advance(200);

    core.handle(CardPlaced{kKnownUid});
    EXPECT_EQ(led.current(), LedPattern::KnownCard);

    advance(600);
    EXPECT_EQ(led.current(), LedPattern::Idle);
}

TEST_F(CardFeedback, NextCardRestartsTheFlashWithItsOwnColour) {
    bootAndSettle();
    core.handle(CardPlaced{kKnownUid});
    advance(400);
    core.handle(CardRemoved{});

    core.handle(CardPlaced{kUnknownUid});
    EXPECT_EQ(led.current(), LedPattern::UnknownCard);

    advance(599);
    EXPECT_EQ(led.current(), LedPattern::UnknownCard);
}

TEST_F(CardFeedback, RemovingACardShowsNothingNew) {
    bootAndSettle();
    core.handle(CardPlaced{kKnownUid});
    advance(600);
    const auto shownBefore = led.shown.size();

    core.handle(CardRemoved{});
    advance(1000);

    EXPECT_EQ(led.shown.size(), shownBefore);
}

TEST_F(CardFeedback, LedPortIsToldOnlyAboutChanges) {
    core.handle(Booted{});
    for (int i = 0; i < 100; ++i) advance(20);  // 2 s of 20 ms ticks

    EXPECT_EQ(led.shown, (std::vector<LedPattern>{LedPattern::Boot, LedPattern::Idle}));
}

TEST_F(CardFeedback, FlashEndsOnTimeWhenTheMillisecondCounterWraps) {
    clock.now = 0xFFFFFFF0u - 5000;
    bootAndSettle();  // now 16 ms before the counter wraps

    core.handle(CardPlaced{kKnownUid});
    advance(599);
    EXPECT_EQ(led.current(), LedPattern::KnownCard);

    advance(1);
    EXPECT_EQ(led.current(), LedPattern::Idle);
}

TEST_F(CardFeedback, CardWithSameLeadingBytesButDifferentLengthIsUnknown) {
    bootAndSettle();

    core.handle(CardPlaced{CardUid{0x04, 0xA1, 0xB2, 0xC3}});

    EXPECT_EQ(led.current(), LedPattern::UnknownCard);
}

}  // namespace
}  // namespace sanja
