// Settings a Parent changes in the Web App: validated by the Box Core, kept
// in Storage across reboots and applied at once, without a restart.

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
    void setBrightness(std::uint8_t percent) override { brightness = percent; }
    LedPattern current = LedPattern::Off;
    std::optional<std::uint8_t> brightness;
};

class FakePower : public Power {
public:
    void powerOff() override { ++powerOffs; }
    int powerOffs = 0;
};

constexpr std::uint32_t kMinuteMs = 60 * 1000;

Settings defaults() {
    Settings settings;
    settings.volume.startVolume = 10;
    settings.volume.speakerMaxVolume = 20;
    settings.volume.headphoneMaxVolume = 12;
    settings.led.brightnessPercent = 100;
    settings.power.autoOffMinutes = 10;
    settings.spotify.redirectUri = "https://example.org/callback/";
    return settings;
}

class SettingsTest : public ::testing::Test {
protected:
    FakeLed led;
    fakes::FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;  // outlives a core: a new core is a reboot
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    FakePower power;
    std::optional<BoxCore> core;

    void boot() {
        core.reset();
        core.emplace(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto, &power},
                     std::vector<Card>{}, defaults());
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

    UpdateSettingsOutcome change(void (*edit)(Settings&)) {
        Settings settings = core->settings();
        edit(settings);
        return core->updateSettings(settings);
    }
};

TEST_F(SettingsTest, ABoxWithoutSavedSettingsUsesTheDefaults) {
    boot();

    const Settings settings = core->settings();
    EXPECT_EQ(settings.volume.startVolume, 10);
    EXPECT_EQ(settings.volume.speakerMaxVolume, 20);
    EXPECT_EQ(settings.volume.headphoneMaxVolume, 12);
    EXPECT_EQ(settings.led.brightnessPercent, 100);
    EXPECT_EQ(settings.power.autoOffMinutes, 10);
    EXPECT_TRUE(settings.playback.pauseOnCardRemoved);
}

TEST_F(SettingsTest, LoweringTheSpeakerLimitBelowThePlayingVolumeLowersItAtOnce) {
    boot();
    core->handle(EncoderTurned{8});  // 18
    ASSERT_EQ(audio.volume, 18);

    EXPECT_EQ(change([](Settings& s) { s.volume.speakerMaxVolume = 14; }), UpdateSettingsOutcome::Ok);

    EXPECT_EQ(audio.volume, 14);
    core->handle(EncoderTurned{5});
    EXPECT_EQ(audio.volume, 14);
}

TEST_F(SettingsTest, ChangedSettingsSurviveAReboot) {
    boot();
    ASSERT_EQ(change([](Settings& s) {
                  s.volume.startVolume = 6;
                  s.volume.speakerMaxVolume = 18;
                  s.volume.headphoneMaxVolume = 9;
                  s.led.brightnessPercent = 30;
                  s.power.autoOffMinutes = 25;
                  s.playback.pauseOnCardRemoved = false;
              }),
              UpdateSettingsOutcome::Ok);

    boot();

    const Settings settings = core->settings();
    EXPECT_EQ(settings.volume.startVolume, 6);
    EXPECT_EQ(settings.volume.speakerMaxVolume, 18);
    EXPECT_EQ(settings.volume.headphoneMaxVolume, 9);
    EXPECT_EQ(settings.led.brightnessPercent, 30);
    EXPECT_EQ(settings.power.autoOffMinutes, 25);
    EXPECT_FALSE(settings.playback.pauseOnCardRemoved);
    EXPECT_EQ(audio.volume, 6);  // the new start volume
    EXPECT_EQ(led.brightness, 30);
}

TEST_F(SettingsTest, SavedSettingsLeaveWhatParentsDoNotSetAsConfigured) {
    boot();
    Settings changed = core->settings();
    changed.led.brightnessPercent = 40;
    changed.spotify.redirectUri = "https://elsewhere.example/";
    ASSERT_EQ(core->updateSettings(changed), UpdateSettingsOutcome::Ok);

    boot();

    EXPECT_EQ(core->settings().led.brightnessPercent, 40);
    EXPECT_EQ(core->spotifyRedirectUri(), "https://example.org/callback/");
}

TEST_F(SettingsTest, UnchangedSettingsAreNotWrittenAgain) {
    boot();
    change([](Settings& s) { s.led.brightnessPercent = 50; });
    ASSERT_EQ(storage.settingsWrites, 1);

    change([](Settings& s) { s.led.brightnessPercent = 50; });

    EXPECT_EQ(storage.settingsWrites, 1);
}

TEST_F(SettingsTest, AStartVolumeAboveEitherLimitIsRejected) {
    boot();

    EXPECT_EQ(change([](Settings& s) { s.volume.startVolume = 21; }), UpdateSettingsOutcome::Invalid);  // speaker 20
    EXPECT_EQ(change([](Settings& s) { s.volume.startVolume = 13; }), UpdateSettingsOutcome::Invalid);  // headphones 12
    EXPECT_EQ(change([](Settings& s) { s.volume.speakerMaxVolume = 9; }), UpdateSettingsOutcome::Invalid);  // start 10
    EXPECT_EQ(change([](Settings& s) { s.volume.startVolume = 12; }), UpdateSettingsOutcome::Ok);
}

TEST_F(SettingsTest, ValuesOutsideTheirRangeAreRejected) {
    boot();

    EXPECT_EQ(change([](Settings& s) { s.volume.speakerMaxVolume = 31; }), UpdateSettingsOutcome::Invalid);
    EXPECT_EQ(change([](Settings& s) { s.volume.headphoneMaxVolume = 31; }), UpdateSettingsOutcome::Invalid);
    EXPECT_EQ(change([](Settings& s) { s.volume.startVolume = 0; }), UpdateSettingsOutcome::Invalid);
    EXPECT_EQ(change([](Settings& s) { s.led.brightnessPercent = 0; }), UpdateSettingsOutcome::Invalid);
    EXPECT_EQ(change([](Settings& s) { s.led.brightnessPercent = 101; }), UpdateSettingsOutcome::Invalid);
    EXPECT_EQ(change([](Settings& s) { s.power.autoOffMinutes = 241; }), UpdateSettingsOutcome::Invalid);
}

TEST_F(SettingsTest, RejectedSettingsChangeNothing) {
    boot();
    core->handle(EncoderTurned{8});  // 18

    change([](Settings& s) {
        s.volume.speakerMaxVolume = 5;  // below the start volume
        s.led.brightnessPercent = 20;
    });

    EXPECT_EQ(core->settings().volume.speakerMaxVolume, 20);
    EXPECT_EQ(core->settings().led.brightnessPercent, 100);
    EXPECT_EQ(audio.volume, 18);
    EXPECT_EQ(led.brightness, 100);
    EXPECT_EQ(storage.settingsWrites, 0);
}

TEST_F(SettingsTest, TheBrightnessChangesAtOnce) {
    boot();
    ASSERT_EQ(led.brightness, 100);

    change([](Settings& s) { s.led.brightnessPercent = 15; });

    EXPECT_EQ(led.brightness, 15);
}

TEST_F(SettingsTest, ALongerAutoOffTimeAppliesToTheRunningIdleTime) {
    storage.networks = {WifiNetwork{"Zuhause", "geheim123"}};  // no setup access point keeps it on
    boot();
    advance(9 * kMinuteMs);

    change([](Settings& s) { s.power.autoOffMinutes = 20; });
    advance(2 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 0);  // the old 10 minutes would have passed

    advance(9 * kMinuteMs);
    EXPECT_EQ(power.powerOffs, 1);
}

TEST_F(SettingsTest, AutoOffCanBeSwitchedOff) {
    boot();

    change([](Settings& s) { s.power.autoOffMinutes = 0; });
    advance(60 * kMinuteMs);

    EXPECT_EQ(power.powerOffs, 0);
}

TEST_F(SettingsTest, InvalidSavedSettingsFallBackToTheDefaults) {
    Settings broken = defaults();
    broken.volume.startVolume = 29;  // above both limits
    storage.settings = broken;

    boot();

    EXPECT_EQ(core->settings().volume.startVolume, 10);
    EXPECT_EQ(audio.volume, 10);
}

TEST_F(SettingsTest, TheBatteryLevelIsKnownAfterTheFirstMeasurement) {
    boot();
    EXPECT_EQ(core->batteryPercent(), std::nullopt);

    core->handle(BatteryMeasured{3270});

    EXPECT_EQ(core->batteryPercent(), 50);
}

}  // namespace
}  // namespace sanja
