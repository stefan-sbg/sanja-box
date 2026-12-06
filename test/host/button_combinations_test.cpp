// Button combinations for Parents: holding Prev + Next opens the setup
// access point, holding all three buttons resets the Parent Accounts.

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

using namespace fakes;

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3};
constexpr std::uint32_t kMinute = 60'000;

class ButtonCombinations : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    std::unique_ptr<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {SdEntry{"1.mp3", false}, SdEntry{"2.mp3", false}, SdEntry{"3.mp3", false}};
        // A set-up box: a Parent Account and the home network are saved.
        storage.networks = {WifiNetwork{"Zuhause", "wlanpass1"}};
        boot();
        core->createFirstParent("Mama", "geheim123");
        core->handle(NetworkConnected{});
    }

    void boot() {
        core.reset();
        network = FakeNetwork{};
        core = std::make_unique<BoxCore>(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                                         std::vector<Card>{Card{kBoboUid, "Bobo", SdFolder{"/bobo"}}});
        core->handle(Booted{});
    }

    void advance(std::uint32_t ms) {
        // Ticks come every few tens of milliseconds on the box.
        const std::uint32_t end = clock.now + ms;
        while (clock.now < end) {
            clock.now = std::min(end, clock.now + 50);
            core->handle(TimeTick{});
        }
    }

    void press(Button button) { core->handle(ButtonPressed{button}); }
    void release(Button button) { core->handle(ButtonReleased{button}); }

    void holdPrevAndNext(std::uint32_t ms) {
        press(Button::Prev);
        press(Button::Next);
        advance(ms);
        release(Button::Prev);
        release(Button::Next);
    }

    bool accessPointOpen() const { return core->networkStatus().setupAccessPointOpen; }
};

TEST_F(ButtonCombinations, HoldingPrevAndNextForFiveSecondsOpensTheAccessPoint) {
    ASSERT_FALSE(network.accessPointOpen);

    press(Button::Prev);
    press(Button::Next);
    advance(4'950);
    EXPECT_FALSE(network.accessPointOpen);

    advance(50);
    EXPECT_TRUE(network.accessPointOpen) << "opens while the buttons are still held";
    EXPECT_TRUE(accessPointOpen());
    EXPECT_EQ(led.current(), LedPattern::Acknowledge);
}

TEST_F(ButtonCombinations, ReleasingEarlierOpensNothing) {
    holdPrevAndNext(4'000);
    advance(10'000);

    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(ButtonCombinations, ReleasingOneButtonInBetweenStartsTheFiveSecondsAgain) {
    press(Button::Prev);
    press(Button::Next);
    advance(3'000);
    release(Button::Next);
    press(Button::Next);
    advance(3'000);
    EXPECT_FALSE(network.accessPointOpen);

    advance(2'000);
    EXPECT_TRUE(network.accessPointOpen);
}

TEST_F(ButtonCombinations, TheAccessPointClosesAfterTenMinutes) {
    holdPrevAndNext(5'000);

    advance(10 * kMinute - 5'000 - 50);
    EXPECT_TRUE(network.accessPointOpen);

    advance(5'100);
    EXPECT_FALSE(network.accessPointOpen);
    EXPECT_FALSE(accessPointOpen());
}

TEST_F(ButtonCombinations, TheAccessPointStaysOpenTenMinutesWhenTheConnectionDrops) {
    holdPrevAndNext(5'000);

    core->handle(NetworkDisconnected{});
    advance(5 * kMinute);
    core->handle(NetworkConnected{});
    advance(2 * kMinute);

    EXPECT_TRUE(network.accessPointOpen) << "a reconnect does not cut the ten minutes short";
    advance(3 * kMinute);
    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(ButtonCombinations, HoldingPrevAndNextAgainRestartsTheTenMinutes) {
    holdPrevAndNext(5'000);
    advance(8 * kMinute);

    holdPrevAndNext(5'000);
    advance(9 * kMinute);

    EXPECT_TRUE(network.accessPointOpen);
    advance(1 * kMinute);
    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(ButtonCombinations, APressWhileAnotherButtonIsHeldDoesNotControlPlayback) {
    core->handle(CardPlaced{kBoboUid});
    player.commands.clear();

    press(Button::Next);  // the first button of the combination still skips
    press(Button::Prev);
    press(Button::PlayPause);

    EXPECT_EQ(player.commands, std::vector<std::string>{"play /bobo/2.mp3"});
}

TEST_F(ButtonCombinations, HoldingAllThreeButtonsForTenSecondsResetsOnlyTheParentAccounts) {
    core->addParent("Papa", "papapass1");
    core->handle(CardPlaced{kBoboUid});
    core->handle(CardRemoved{});
    const auto positionsBefore = storage.positions;
    const auto session = core->login("Mama", "geheim123").token;

    press(Button::Prev);
    press(Button::PlayPause);
    press(Button::Next);
    advance(9'950);
    EXPECT_FALSE(core->isFirstRun());

    advance(50);
    EXPECT_TRUE(core->isFirstRun());
    EXPECT_EQ(core->parentOfSession(session), std::nullopt);
    EXPECT_EQ(core->login("Papa", "papapass1").outcome, SessionResult::Outcome::WrongCredentials);
    EXPECT_EQ(led.current(), LedPattern::Acknowledge);

    // Cards, Positions and networks stay; the reset survives a reboot.
    EXPECT_EQ(core->savedNetworks(), std::vector<std::string>{"Zuhause"});
    EXPECT_EQ(storage.positions, positionsBefore);
    boot();
    EXPECT_TRUE(core->isFirstRun());
    player.commands.clear();
    core->handle(CardPlaced{kBoboUid});
    EXPECT_EQ(player.commands.size(), 1u) << "the Card still plays";
}

TEST_F(ButtonCombinations, HoldingAllThreeButtonsDoesNotOpenTheAccessPoint) {
    press(Button::Prev);
    press(Button::PlayPause);
    press(Button::Next);
    advance(6'000);

    EXPECT_FALSE(network.accessPointOpen);
    EXPECT_FALSE(core->isFirstRun());
}

TEST_F(ButtonCombinations, AButtonHeldAtBootIsNotPartOfACombination) {
    // Buttons report releases they never reported as pressed when they were
    // held at boot; that must not confuse the combination.
    release(Button::Prev);
    press(Button::Next);
    advance(6'000);

    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(ButtonCombinations, DeletingTheLastNetworkKeepsTheAccessPointOpenTenMinutesFromThen) {
    holdPrevAndNext(5'000);
    ASSERT_TRUE(network.accessPointOpen);
    advance(8 * kMinute);

    core->deleteNetwork("Zuhause");
    advance(10 * kMinute - 100);
    EXPECT_TRUE(network.accessPointOpen) << "as on a fresh box";
    advance(100);
    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(ButtonCombinations, HoldingPrevAndNextReopensTheAccessPointOfABoxWithoutNetworks) {
    core->deleteNetwork("Zuhause");
    advance(10 * kMinute);
    ASSERT_FALSE(network.accessPointOpen);

    holdPrevAndNext(5'000);

    EXPECT_TRUE(network.accessPointOpen);
}

}  // namespace
}  // namespace sanja
