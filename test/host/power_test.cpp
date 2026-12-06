#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"

namespace sanja {
namespace {

class FakeLed : public LedPort {
public:
    void show(LedPattern pattern) override { current = pattern; }
    void setBatteryLevel(std::uint8_t percent) override { batteryPercent = percent; }
    LedPattern current = LedPattern::Off;
    std::optional<std::uint8_t> batteryPercent;
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

class FakePower : public Power {
public:
    void powerOff() override { ++powerOffs; }
    int powerOffs = 0;
};

using Commands = std::vector<std::string>;

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

constexpr std::uint32_t kMinuteMs = 60 * 1000;

class PowerTest : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakePower power;
    std::optional<BoxCore> core;

    void SetUp() override { sd.folders["/bobo"] = {SdEntry{"01 a.mp3", false}, SdEntry{"02 b.mp3", false}}; }

    void boot(Settings settings = {}) {
        core.emplace(BoxCore::Ports{led, clock, sd, player, audio, storage, &power},
                     std::vector<Card>{Card{kBoboUid, "Bobo", SdFolder{"/bobo"}}}, settings);
        core->handle(Booted{});
    }

    // Moves the clock on in 20 ms ticks, as the firmware does.
    void advance(std::uint32_t ms) {
        for (std::uint32_t passed = 0; passed < ms;) {
            const std::uint32_t step = std::min<std::uint32_t>(20, ms - passed);
            clock.now += step;
            passed += step;
            core->handle(TimeTick{});
        }
    }

    void handle(const Event& event) { core->handle(event); }
    void press() { handle(EncoderPressed{}); }
    void release() { handle(EncoderReleased{}); }
    void tap() {
        press();
        advance(200);
        release();
    }
    void battery(std::uint16_t millivolts) { handle(BatteryMeasured{millivolts}); }
};

// Encoder gestures

TEST_F(PowerTest, HoldingTheEncoderForTwoSecondsPowersTheBoxOff) {
    boot();

    press();
    advance(1980);
    EXPECT_EQ(power.powerOffs, 0);

    advance(20);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, ReleasingTheEncoderBeforeTwoSecondsDoesNotPowerOff) {
    boot();

    press();
    advance(1900);
    release();
    advance(5000);

    EXPECT_EQ(power.powerOffs, 0);
}

TEST_F(PowerTest, TappingTheEncoderShowsTheBatteryLevelForThreeSeconds) {
    boot();
    battery(3270);
    advance(5000);

    tap();

    EXPECT_EQ(led.current, LedPattern::Battery);
    EXPECT_EQ(led.batteryPercent, 50);
    advance(2980);
    EXPECT_EQ(led.current, LedPattern::Battery);
    advance(20);
    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(PowerTest, AReleaseWithoutAPressIsNotATap) {
    // The press that woke the box is still held at boot; its release is
    // reported without a press.
    boot();
    battery(3270);
    advance(5000);

    release();

    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(PowerTest, PoweringOffSavesThePositionAndStopsThePlayer) {
    boot();
    handle(CardPlaced{kBoboUid});
    handle(TrackEnded{player.lastPlayId});
    handle(TrackProgress{player.lastPlayId, 12000, 0});

    press();
    advance(2000);

    EXPECT_EQ(power.powerOffs, 1);
    EXPECT_EQ(player.commands.back(), "stop");
    EXPECT_EQ(storage.positions[FakeStorage::key(kBoboUid)], (Position{1, 12000}));
    EXPECT_EQ(led.current, LedPattern::Off);
}

TEST_F(PowerTest, AfterPoweringOffTheBoxDoesNothingMore) {
    boot();
    press();
    advance(2000);

    advance(60 * kMinuteMs);
    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(power.powerOffs, 1);
    EXPECT_TRUE(player.commands.empty());
}

// Auto-off

TEST_F(PowerTest, TheBoxPowersOffAfterTenMinutesWithoutPlayback) {
    boot();

    advance(10 * kMinuteMs - 20);
    EXPECT_EQ(power.powerOffs, 0);

    advance(20);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, TheBoxNeverPowersOffWhilePlaying) {
    boot();
    handle(CardPlaced{kBoboUid});

    advance(60 * kMinuteMs);

    EXPECT_EQ(power.powerOffs, 0);
}

TEST_F(PowerTest, TheIdleTimeCountsFromWhenPlaybackPaused) {
    boot();
    handle(CardPlaced{kBoboUid});
    advance(30 * kMinuteMs);
    handle(CardRemoved{});

    advance(10 * kMinuteMs - 20);
    EXPECT_EQ(power.powerOffs, 0);

    advance(20);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, TheIdleTimeCountsFromWhenTheContentEnded) {
    sd.folders["/bobo"] = {SdEntry{"01 a.mp3", false}};
    boot();
    handle(CardPlaced{kBoboUid});
    advance(30 * kMinuteMs);
    handle(TrackEnded{player.lastPlayId});

    advance(10 * kMinuteMs - 20);
    EXPECT_EQ(power.powerOffs, 0);

    advance(20);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, TheChildUsingTheBoxRestartsTheIdleTime) {
    boot();
    advance(9 * kMinuteMs);
    handle(EncoderTurned{1});
    advance(9 * kMinuteMs);
    tap();
    advance(9 * kMinuteMs);
    handle(ButtonPressed{Button::Next});
    advance(9 * kMinuteMs);
    handle(CardPlaced{CardUid{0xDE, 0xAD, 0xBE, 0xEF}});  // unknown Card
    advance(9 * kMinuteMs);

    EXPECT_EQ(power.powerOffs, 0);
}

TEST_F(PowerTest, TheIdleTimeIsASetting) {
    Settings settings;
    settings.power.autoOffMinutes = 3;
    boot(settings);

    advance(3 * kMinuteMs);

    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, AnIdleTimeOfZeroNeverPowersOff) {
    Settings settings;
    settings.power.autoOffMinutes = 0;
    boot(settings);

    advance(120 * kMinuteMs);

    EXPECT_EQ(power.powerOffs, 0);
}

}  // namespace
}  // namespace sanja
