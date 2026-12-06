#include <gtest/gtest.h>

#include <memory>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;

class WifiSetup : public ::testing::Test {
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

    // Power-on, or a reboot that keeps Storage: Wi-Fi starts from scratch.
    void boot() {
        core.reset();
        network = FakeNetwork{};
        core = std::make_unique<BoxCore>(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                                         std::vector<Card>{});
        core->handle(Booted{});
    }

    void advance(std::uint32_t ms) {
        clock.now += ms;
        core->handle(TimeTick{});
    }

    NetworkState state() const { return core->networkStatus().state; }
};

TEST_F(WifiSetup, FreshBoxOpensTheSetupAccessPoint) {
    boot();

    EXPECT_TRUE(network.accessPointOpen);
    EXPECT_TRUE(core->networkStatus().setupAccessPointOpen);
    EXPECT_EQ(state(), NetworkState::NotConfigured);
    EXPECT_TRUE(network.joining.empty());
}

TEST_F(WifiSetup, TheSetupAccessPointOfAFreshBoxClosesAfterTenMinutesWithoutAParent) {
    boot();

    advance(10 * 60 * 1000 - 1);
    EXPECT_TRUE(network.accessPointOpen);

    advance(1);
    EXPECT_FALSE(network.accessPointOpen);
    EXPECT_FALSE(core->networkStatus().setupAccessPointOpen);
    EXPECT_EQ(state(), NetworkState::NotConfigured);
}

TEST_F(WifiSetup, AParentUsingTheWebAppKeepsTheSetupAccessPointOpen) {
    boot();
    advance(9 * 60 * 1000);
    const std::string session = core->createFirstParent("Mama", "geheim123").token;
    advance(9 * 60 * 1000);
    core->useSession(session);

    advance(10 * 60 * 1000 - 1);
    EXPECT_TRUE(network.accessPointOpen);
    advance(1);
    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(WifiSetup, BoxWithASavedNetworkJoinsItWithoutAccessPoint) {
    storage.networks = {WifiNetwork{"Zuhause", "wlanpass1"}};

    boot();

    ASSERT_EQ(network.joining.size(), 1u);
    ASSERT_EQ(network.joining[0].size(), 1u);
    EXPECT_EQ(network.joining[0][0].ssid, "Zuhause");
    EXPECT_EQ(network.joining[0][0].password, "wlanpass1");
    EXPECT_FALSE(network.accessPointOpen);
    EXPECT_EQ(state(), NetworkState::Connecting);
}

TEST_F(WifiSetup, NoAccessPointOpensWhenNoKnownNetworkIsInRange) {
    storage.networks = {WifiNetwork{"Zuhause", "wlanpass1"}};
    boot();

    core->handle(NetworkConnectFailed{});
    advance(60 * 60 * 1000);

    EXPECT_FALSE(network.accessPointOpen);
    EXPECT_FALSE(core->networkStatus().setupAccessPointOpen);
    EXPECT_EQ(state(), NetworkState::Failed);
}

TEST_F(WifiSetup, AddedNetworkIsSavedAndJoined) {
    boot();

    EXPECT_EQ(core->addNetwork("Zuhause", "wlanpass1"), AddNetworkOutcome::Ok);

    EXPECT_EQ(core->savedNetworks(), std::vector<std::string>{"Zuhause"});
    ASSERT_EQ(network.joining.size(), 1u);
    EXPECT_EQ(network.joining.back()[0].ssid, "Zuhause");
    EXPECT_EQ(state(), NetworkState::Connecting);
    EXPECT_TRUE(network.accessPointOpen) << "the phone is still on the access point";

    boot();
    EXPECT_EQ(core->savedNetworks(), std::vector<std::string>{"Zuhause"});
    EXPECT_FALSE(network.accessPointOpen);
}

TEST_F(WifiSetup, AccessPointClosesAMinuteAfterTheBoxJoinedTheNetwork) {
    boot();
    core->addNetwork("Zuhause", "wlanpass1");

    core->handle(NetworkConnected{});
    EXPECT_EQ(state(), NetworkState::Connected);

    advance(59'999);
    EXPECT_TRUE(network.accessPointOpen) << "the phone still needs to learn the new address";

    advance(1);
    EXPECT_FALSE(network.accessPointOpen);
    EXPECT_FALSE(core->networkStatus().setupAccessPointOpen);
    EXPECT_EQ(state(), NetworkState::Connected);
}

TEST_F(WifiSetup, AccessPointStaysOpenWhenJoiningFails) {
    boot();
    core->addNetwork("Zuhause", "vertippt1");

    core->handle(NetworkConnectFailed{});
    advance(9 * 60 * 1000);

    EXPECT_EQ(state(), NetworkState::Failed);
    EXPECT_TRUE(network.accessPointOpen) << "the Parent can correct the password";
}

TEST_F(WifiSetup, AccessPointStaysOpenWhenTheConnectionDropsBeforeItCloses) {
    boot();
    core->addNetwork("Zuhause", "wlanpass1");
    core->handle(NetworkConnected{});
    advance(30'000);

    core->handle(NetworkDisconnected{});
    advance(60'000);

    EXPECT_EQ(state(), NetworkState::Connecting);
    EXPECT_TRUE(network.accessPointOpen);
}

TEST_F(WifiSetup, NetworkNeedsAValidSsidAndWpaPassword) {
    boot();

    EXPECT_EQ(core->addNetwork("", "wlanpass1"), AddNetworkOutcome::Invalid);
    EXPECT_EQ(core->addNetwork(std::string(33, 'x'), "wlanpass1"), AddNetworkOutcome::Invalid);
    EXPECT_EQ(core->addNetwork("Zuhause", "kurz"), AddNetworkOutcome::Invalid);
    EXPECT_EQ(core->addNetwork("Zuhause", std::string(64, 'x')), AddNetworkOutcome::Invalid);
    EXPECT_TRUE(core->savedNetworks().empty());
    EXPECT_TRUE(network.joining.empty());

    EXPECT_EQ(core->addNetwork(std::string(32, 'x'), std::string(63, 'x')), AddNetworkOutcome::Ok);
    EXPECT_EQ(core->addNetwork("Offenes Netz", ""), AddNetworkOutcome::Ok) << "open networks have no password";
}

TEST_F(WifiSetup, AtMostThreeNetworksAreSaved) {
    boot();
    core->addNetwork("Zuhause", "wlanpass1");
    core->addNetwork("Oma", "wlanpass2");
    core->addNetwork("Ferienhaus", "wlanpass3");

    EXPECT_EQ(core->addNetwork("Nachbar", "wlanpass4"), AddNetworkOutcome::Full);

    EXPECT_EQ(core->savedNetworks(), (std::vector<std::string>{"Zuhause", "Oma", "Ferienhaus"}));
}

TEST_F(WifiSetup, AddingASavedNetworkAgainReplacesItsPassword) {
    boot();
    core->addNetwork("Zuhause", "vertippt1");
    core->addNetwork("Oma", "wlanpass2");
    core->addNetwork("Ferienhaus", "wlanpass3");

    EXPECT_EQ(core->addNetwork("Zuhause", "richtig12"), AddNetworkOutcome::Ok);

    EXPECT_EQ(core->savedNetworks(), (std::vector<std::string>{"Zuhause", "Oma", "Ferienhaus"}));
    EXPECT_EQ(network.joining.back()[0].password, "richtig12");
}

TEST_F(WifiSetup, DeletingASavedNetworkMakesRoomForAnother) {
    boot();
    core->addNetwork("Zuhause", "wlanpass1");
    core->addNetwork("Oma", "wlanpass2");
    core->addNetwork("Ferienhaus", "wlanpass3");

    EXPECT_EQ(core->deleteNetwork("Oma"), DeleteNetworkOutcome::Ok);

    EXPECT_EQ(core->savedNetworks(), (std::vector<std::string>{"Zuhause", "Ferienhaus"}));
    EXPECT_EQ(core->addNetwork("Nachbar", "wlanpass4"), AddNetworkOutcome::Ok);
    boot();
    EXPECT_EQ(core->savedNetworks(), (std::vector<std::string>{"Zuhause", "Ferienhaus", "Nachbar"}));
}

TEST_F(WifiSetup, DeletingANetworkJoinsTheRemainingOnes) {
    storage.networks = {WifiNetwork{"Zuhause", "wlanpass1"}, WifiNetwork{"Oma", "wlanpass2"}};
    boot();
    core->handle(NetworkConnected{});

    core->deleteNetwork("Zuhause");

    ASSERT_EQ(network.joining.back().size(), 1u) << "the box leaves Zuhause if it is on it";
    EXPECT_EQ(network.joining.back()[0].ssid, "Oma");
    EXPECT_FALSE(network.accessPointOpen);

    core->handle(NetworkDisconnected{});
    EXPECT_EQ(state(), NetworkState::Connecting);
    core->handle(NetworkConnected{});
    EXPECT_EQ(state(), NetworkState::Connected);
}

TEST_F(WifiSetup, DeletingTheLastNetworkOpensTheSetupAccessPointAsOnAFreshBox) {
    storage.networks = {WifiNetwork{"Zuhause", "wlanpass1"}};
    boot();
    core->handle(NetworkConnected{});

    core->deleteNetwork("Zuhause");

    EXPECT_TRUE(network.joining.back().empty()) << "the box leaves the deleted network";
    EXPECT_TRUE(network.accessPointOpen);
    EXPECT_EQ(state(), NetworkState::NotConfigured);
    core->handle(NetworkDisconnected{});
    advance(10 * 60 * 1000 - 1);
    EXPECT_EQ(state(), NetworkState::NotConfigured);
    EXPECT_TRUE(core->networkStatus().setupAccessPointOpen);
    advance(1);
    EXPECT_FALSE(core->networkStatus().setupAccessPointOpen) << "as on a fresh box, after 10 minutes";
}

TEST_F(WifiSetup, DeletingAnUnknownNetworkChangesNothing) {
    storage.networks = {WifiNetwork{"Zuhause", "wlanpass1"}};
    boot();
    const auto joins = network.joining.size();

    EXPECT_EQ(core->deleteNetwork("Nachbar"), DeleteNetworkOutcome::NotFound);

    EXPECT_EQ(core->savedNetworks(), std::vector<std::string>{"Zuhause"});
    EXPECT_EQ(network.joining.size(), joins);
}

}  // namespace
}  // namespace sanja
