// Pairing the box with a Spotify Bridge: the Pairing Code a Parent enters,
// keeping it, and the state the Web App shows.

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_bridge.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;
using Commands = std::vector<std::string>;

class BridgePairing : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    FakeBridge bridge;
    std::unique_ptr<BoxCore> core = makeCore();

    std::unique_ptr<BoxCore> makeCore() {
        BoxCore::Ports ports{led, clock, sd, player, audio, storage, network, crypto};
        ports.bridge = &bridge;
        auto made = std::make_unique<BoxCore>(ports, std::vector<Card>{});
        made->handle(Booted{});
        return made;
    }

    // Power-cycles the box: a new core on the same Storage.
    void reboot() {
        bridge.commands.clear();
        core = makeCore();
    }
};

TEST_F(BridgePairing, FreshBoxIsNotPairedAndConnectsToNothing) {
    EXPECT_EQ(core->bridgeState(), BridgeState::NotPaired);
    EXPECT_EQ(bridge.commands, Commands{});
}

TEST_F(BridgePairing, PairingConnectsWithTheCode) {
    EXPECT_TRUE(core->pairBridge("ABCD-EFGH-2345"));
    EXPECT_EQ(bridge.commands, Commands{"connect ABCDEFGH2345"});
    EXPECT_EQ(core->bridgeState(), BridgeState::Connecting);
}

TEST_F(BridgePairing, CaseSpacesAndDashesInTheCodeDoNotMatter) {
    for (const char* typed : {"ABCDEFGH2345", "abcd-efgh-2345", " abcd efgh 2345 ", "AbCdEf--Gh 23-45"}) {
        bridge.commands.clear();
        EXPECT_TRUE(core->pairBridge(typed)) << typed;
        EXPECT_EQ(bridge.commands, Commands{"connect ABCDEFGH2345"}) << typed;
    }
}

TEST_F(BridgePairing, MalformedCodeIsRejectedAndThePairingStays) {
    core->pairBridge("ABCD-EFGH-2345");
    bridge.commands.clear();
    // Too short, too long, characters no code has (0, 1, I, O), others.
    for (const char* typed : {"", "ABCD-EFGH-234", "ABCD-EFGH-23456", "ABCD-EFGH-0000", "ABCD-EFGH-1111",
                              "ABCD-EFGH-IIII", "ABCD-EFGH-OOOO", "ABCD-EFGH-23ä", "ABCD/EFGH/2345"}) {
        EXPECT_FALSE(core->pairBridge(typed)) << typed;
    }
    EXPECT_EQ(bridge.commands, Commands{});
    reboot();
    EXPECT_EQ(bridge.commands, Commands{"connect ABCDEFGH2345"});
}

TEST_F(BridgePairing, StateFollowsTheConnection) {
    core->pairBridge("ABCD-EFGH-2345");
    const std::vector<std::pair<BridgeConnection, BridgeState>> states = {
        {BridgeConnection::Connecting, BridgeState::Connecting},
        {BridgeConnection::Unreachable, BridgeState::Unreachable},
        {BridgeConnection::WrongCode, BridgeState::WrongCode},
        {BridgeConnection::Incompatible, BridgeState::Incompatible},
        {BridgeConnection::NotLoggedIn, BridgeState::NotLoggedIn},
        {BridgeConnection::Ready, BridgeState::Ready},
    };
    for (const auto& [connection, state] : states) {
        bridge.connection = connection;
        EXPECT_EQ(core->bridgeState(), state);
    }
}

TEST_F(BridgePairing, DaysSoloistHasLeftComeFromThePairedBridge) {
    bridge.daysLeft = 5;
    EXPECT_EQ(core->bridgeSoloistDaysLeft(), std::nullopt);
    core->pairBridge("ABCD-EFGH-2345");
    EXPECT_EQ(core->bridgeSoloistDaysLeft(), 5);
    bridge.daysLeft = std::nullopt;
    EXPECT_EQ(core->bridgeSoloistDaysLeft(), std::nullopt);
    bridge.daysLeft = 0;
    core->unpairBridge();
    EXPECT_EQ(core->bridgeSoloistDaysLeft(), std::nullopt);
}

TEST_F(BridgePairing, PairingSurvivesARestart) {
    core->pairBridge("ABCD-EFGH-2345");
    reboot();
    EXPECT_EQ(bridge.commands, Commands{"connect ABCDEFGH2345"});
    EXPECT_EQ(core->bridgeState(), BridgeState::Connecting);
}

TEST_F(BridgePairing, UnpairingDisconnectsAndForgetsTheCode) {
    core->pairBridge("ABCD-EFGH-2345");
    bridge.connection = BridgeConnection::Ready;
    bridge.commands.clear();
    core->unpairBridge();
    EXPECT_EQ(bridge.commands, Commands{"disconnect"});
    EXPECT_EQ(core->bridgeState(), BridgeState::NotPaired);
    reboot();
    EXPECT_EQ(bridge.commands, Commands{});
    EXPECT_EQ(core->bridgeState(), BridgeState::NotPaired);
}

TEST_F(BridgePairing, BoxBuiltWithoutTheBridgeCannotBePaired) {
    BoxCore plain{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto}, {}};
    EXPECT_FALSE(plain.bridgeAvailable());
    EXPECT_FALSE(plain.pairBridge("ABCD-EFGH-2345"));
    EXPECT_EQ(plain.bridgeSoloistDaysLeft(), std::nullopt);
    EXPECT_TRUE(core->bridgeAvailable());
}

}  // namespace
}  // namespace sanja
