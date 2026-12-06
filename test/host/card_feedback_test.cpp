#include <gtest/gtest.h>

#include <vector>

#include "box_core/box_core.hpp"

namespace sanja {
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
    BoxCore core{BoxCore::Ports{led, clock},
                 {Card{kKnownUid, "Bobo Siebenschläfer", SdFolder{"/bobo"}}}};

    void advance(std::uint32_t ms) {
        clock.now += ms;
        core.handle(TimeTick{});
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

}  // namespace
}  // namespace sanja
