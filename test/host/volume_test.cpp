#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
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
    void setVolumeLevel(std::uint8_t volume, std::uint8_t maxVolume) override {
        shownVolume = volume;
        shownMaxVolume = maxVolume;
    }
    LedPattern current = LedPattern::Off;
    std::uint8_t shownVolume = 0;
    std::uint8_t shownMaxVolume = 0;
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

// Start volume 10, speaker limit 20, headphone limit 12.
Settings testSettings() {
    Settings settings;
    settings.volume.startVolume = 10;
    settings.volume.speakerMaxVolume = 20;
    settings.volume.headphoneMaxVolume = 12;
    return settings;
}

class Volume : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    std::optional<BoxCore> core;

    void boot(Settings settings = testSettings()) {
        core.emplace(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                     std::vector<Card>{Card{kBoboUid, "Bobo Siebenschläfer", SdFolder{"/bobo"}}}, settings);
        core->handle(Booted{});
        advance(5000);  // past the boot animation
    }

    void advance(std::uint32_t ms) {
        clock.now += ms;
        core->handle(TimeTick{});
    }

    void turn(std::int16_t detents) { core->handle(EncoderTurned{detents}); }
};

TEST_F(Volume, AfterBootTheVolumeIsTheStartVolumeOnTheSpeaker) {
    boot();

    EXPECT_EQ(audio.volume, 10);
    EXPECT_EQ(audio.speakerOn, true);
}

TEST_F(Volume, AStartVolumeAboveTheSpeakerLimitStartsAtTheLimit) {
    Settings settings = testSettings();
    settings.volume.startVolume = 25;

    boot(settings);

    EXPECT_EQ(audio.volume, 20);
}

TEST_F(Volume, WithHeadphonesPluggedInAtBootTheSpeakerStaysOffAndTheHeadphoneLimitApplies) {
    Settings settings = testSettings();
    settings.volume.startVolume = 15;
    core.emplace(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto}, std::vector<Card>{},
                 settings);

    // The firmware reports plugged-in headphones before Booted.
    core->handle(HeadphonesPlugged{});
    core->handle(Booted{});

    EXPECT_EQ(audio.speakerOn, false);
    EXPECT_EQ(audio.volume, 12);
}

TEST_F(Volume, LimitsAboveTheVolumeScaleStopAtFullScale) {
    Settings settings = testSettings();
    settings.volume.speakerMaxVolume = 200;

    boot(settings);
    turn(250);

    EXPECT_EQ(audio.volume, kMaxVolume);
}

TEST_F(Volume, TurningTheEncoderChangesTheVolumeByOneStepPerDetent) {
    boot();

    turn(3);
    EXPECT_EQ(audio.volume, 13);

    turn(-5);
    EXPECT_EQ(audio.volume, 8);
}

TEST_F(Volume, TheSpeakerVolumeStopsAtTheSpeakerLimit) {
    boot();

    turn(15);

    EXPECT_EQ(audio.volume, 20);
}

TEST_F(Volume, TheVolumeStopsAtSilence) {
    boot();

    turn(-15);
    EXPECT_EQ(audio.volume, 0);

    turn(1);
    EXPECT_EQ(audio.volume, 1);
}

TEST_F(Volume, TurningShowsTheVolumeOutOfTheActiveLimitOnTheRing) {
    boot();

    turn(2);

    EXPECT_EQ(led.current, LedPattern::Volume);
    EXPECT_EQ(led.shownVolume, 12);
    EXPECT_EQ(led.shownMaxVolume, 20);
}

TEST_F(Volume, TheRingGoesBackTwoSecondsAfterTheLastTurn) {
    boot();
    turn(1);
    advance(1500);
    turn(1);

    advance(1999);
    EXPECT_EQ(led.current, LedPattern::Volume);
    EXPECT_EQ(led.shownVolume, 12);

    advance(1);
    EXPECT_EQ(led.current, LedPattern::Idle);
}

TEST_F(Volume, WhileATrackPlaysTheRingGoesBackToTheProgress) {
    sd.folders["/bobo"] = {SdEntry{"01 Bobo.mp3", false}};
    boot();
    core->handle(CardPlaced{kBoboUid});
    advance(1000);

    turn(1);
    EXPECT_EQ(led.current, LedPattern::Volume);

    advance(2000);
    EXPECT_EQ(led.current, LedPattern::Progress);
}

TEST_F(Volume, TurningAtTheLimitStillShowsTheVolume) {
    boot();
    turn(10);
    advance(2000);

    turn(1);

    EXPECT_EQ(led.current, LedPattern::Volume);
    EXPECT_EQ(led.shownVolume, 20);
}

TEST_F(Volume, WithHeadphonesTheRingShowsTheVolumeOutOfTheHeadphoneLimit) {
    boot();
    core->handle(HeadphonesPlugged{});

    turn(-1);

    EXPECT_EQ(led.shownVolume, 9);
    EXPECT_EQ(led.shownMaxVolume, 12);
}

TEST_F(Volume, PluggingInHeadphonesSwitchesTheSpeakerOffAndClampsToTheHeadphoneLimit) {
    boot();
    turn(8);  // 18

    core->handle(HeadphonesPlugged{});

    EXPECT_EQ(audio.speakerOn, false);
    EXPECT_EQ(audio.volume, 12);
}

TEST_F(Volume, WithHeadphonesTheVolumeStopsAtTheHeadphoneLimit) {
    boot();
    core->handle(HeadphonesPlugged{});

    turn(5);

    EXPECT_EQ(audio.volume, 12);
}

TEST_F(Volume, PluggingInHeadphonesKeepsAVolumeBelowTheHeadphoneLimit) {
    boot();
    turn(-4);  // 6

    core->handle(HeadphonesPlugged{});

    EXPECT_EQ(audio.volume, 6);
}

TEST_F(Volume, UnpluggingHeadphonesSwitchesTheSpeakerBackOnAtTheSameVolume) {
    boot();
    core->handle(HeadphonesPlugged{});
    turn(1);  // 11

    core->handle(HeadphonesUnplugged{});

    EXPECT_EQ(audio.speakerOn, true);
    EXPECT_EQ(audio.volume, 11);
}

TEST_F(Volume, AfterUnpluggingTheSpeakerLimitAppliesAgain) {
    boot();
    core->handle(HeadphonesPlugged{});
    core->handle(HeadphonesUnplugged{});

    turn(15);

    EXPECT_EQ(audio.volume, 20);
}

}  // namespace
}  // namespace sanja
