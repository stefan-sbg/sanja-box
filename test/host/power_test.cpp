#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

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
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    FakePower power;
    std::optional<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {SdEntry{"01 a.mp3", false}, SdEntry{"02 b.mp3", false}};
        // A saved network: the setup access point stays closed.
        storage.networks = {WifiNetwork{"Zuhause", "geheim123"}};
    }

    void boot(Settings settings = {}) {
        core.emplace(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto, &power},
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

// Parent activity

TEST_F(PowerTest, AParentUsingTheWebAppRestartsTheIdleTime) {
    boot();
    const std::string session = core->createFirstParent("Mama", "geheim123").token;
    advance(9 * kMinuteMs);
    EXPECT_EQ(core->useSession(session), "Mama");
    advance(9 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 0);

    advance(kMinuteMs);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, ARequestWithoutAValidSessionDoesNotKeepTheBoxOn) {
    boot();
    advance(9 * kMinuteMs);
    EXPECT_EQ(core->useSession("ausgedacht"), std::nullopt);
    advance(kMinuteMs);

    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, TheBoxStaysOnWhileTheSetupAccessPointIsOpen) {
    storage.networks.clear();  // a fresh box opens it
    boot();
    ASSERT_TRUE(network.accessPointOpen);

    advance(10 * kMinuteMs);

    EXPECT_EQ(power.powerOffs, 0);
}

TEST_F(PowerTest, TheIdleTimeCountsFromWhenLearningEnded) {
    boot();
    advance(9 * kMinuteMs);
    core->startLearning();
    advance(4 * kMinuteMs);
    core->stopLearning();

    advance(10 * kMinuteMs - 20);
    EXPECT_EQ(power.powerOffs, 0);
    advance(20);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, TheBoxStaysOnWhileAnSdUploadIsInProgress) {
    sd.folders["/Bobo"] = {};
    boot();
    SdUploadStart upload = core->startSdUpload("Bobo", "01 a.mp3", 1000);
    ASSERT_EQ(upload.outcome, SdOutcome::Ok);

    advance(20 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 0);

    upload.upload.reset();  // received or broken off
    advance(10 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(PowerTest, TheBoxStaysOnWhileItIsKeptAwake) {
    boot();
    std::optional<KeepAwake> firmwareUpload = core->keepAwake();

    advance(20 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 0);

    firmwareUpload.reset();
    advance(10 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 1);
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

// Battery

TEST_F(PowerTest, TheBatteryLevelFollowsTheLiFePO4Curve) {
    boot();
    const auto levelAt = [&](std::uint16_t millivolts) {
        battery(millivolts);
        tap();
        return led.batteryPercent;
    };

    EXPECT_EQ(levelAt(3600), 100);  // charging
    EXPECT_EQ(levelAt(3400), 100);
    EXPECT_EQ(levelAt(3285), 60);
    EXPECT_EQ(levelAt(3200), 20);
    EXPECT_EQ(levelAt(3000), 8);
    EXPECT_EQ(levelAt(2800), 0);
    EXPECT_EQ(levelAt(2600), 0);
}

TEST_F(PowerTest, ATapBeforeTheFirstMeasurementShowsNothing) {
    boot();
    advance(5000);

    tap();

    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(PowerTest, ALowBatteryBlinksOrangeOnTheRingEveryMinute) {
    boot();
    advance(5000);

    battery(3050);
    battery(3040);
    battery(3050);
    EXPECT_EQ(led.current, LedPattern::BatteryLow);

    advance(3000);
    EXPECT_EQ(led.current, LedPattern::Idle);

    advance(kMinuteMs - 3000);
    EXPECT_EQ(led.current, LedPattern::BatteryLow);
}

TEST_F(PowerTest, ASingleLowMeasurementIsOnlyASagUnderLoad) {
    boot();
    advance(5000);

    battery(3040);
    battery(3040);
    battery(3100);
    battery(3040);
    advance(2 * kMinuteMs);

    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(PowerTest, ChargingEndsTheLowBattery) {
    boot();
    advance(5000);
    battery(3000);
    battery(3000);
    battery(3000);
    advance(5000);

    battery(3450);
    advance(2 * kMinuteMs);

    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(PowerTest, ACriticalBatterySavesThePositionAndPowersOff) {
    boot();
    handle(CardPlaced{kBoboUid});
    handle(TrackProgress{player.lastPlayId, 12000, 0});

    battery(2900);
    battery(2880);
    EXPECT_EQ(power.powerOffs, 0);

    battery(2890);
    EXPECT_EQ(power.powerOffs, 1);
    EXPECT_EQ(storage.positions[FakeStorage::key(kBoboUid)], (Position{0, 12000}));
}

TEST_F(PowerTest, ACriticalMeasurementBetweenHigherOnesDoesNotPowerOff) {
    boot();

    battery(2880);
    battery(2880);
    battery(2950);
    battery(2880);

    EXPECT_EQ(power.powerOffs, 0);
}

}  // namespace
}  // namespace sanja
