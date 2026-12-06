// Connecting the Child's Spotify Account (ADR 0002): Client ID, PKCE
// authorization, the relay's callback, token storage and refresh.

#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <string>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fake_spotify.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;
using State = SpotifyConnectionState;
using AuthOutcome = SpotifyAuthorization::Outcome;
using CallbackOutcome = SpotifyCallbackOutcome;

constexpr const char* kClientId = "0123456789abcdef0123456789abcdef";
constexpr const char* kRelay = "https://stefan-sbg.github.io/sanja-box/callback/";
constexpr std::uint32_t kMinute = 60 * 1000;

// The query parameters of a URL, still percent-encoded.
std::map<std::string, std::string> queryOf(const std::string& url) {
    std::map<std::string, std::string> params;
    std::size_t start = url.find('?');
    while (start != std::string::npos) {
        ++start;
        const std::size_t end = url.find('&', start);
        const std::string pair = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const std::size_t eq = pair.find('=');
        params[pair.substr(0, eq)] = eq == std::string::npos ? "" : pair.substr(eq + 1);
        start = end;
    }
    return params;
}

class SpotifyConnect : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    FakeSpotifyAccounts spotify;
    FakeSpotifyReceiver receiver;
    FakeSpotifyWebApi webApi;
    std::unique_ptr<BoxCore> core = makeCore();

    std::unique_ptr<BoxCore> makeCore() {
        auto made = std::make_unique<BoxCore>(
            BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto, nullptr,
                           SpotifyPorts{spotify, receiver, webApi}},
            std::vector<Card>{});
        made->handle(Booted{});
        return made;
    }

    // Power-cycles the box: a new core on the same Storage.
    void reboot() { core = makeCore(); }

    // The state of a fresh authorization, as Spotify hands it to the relay.
    std::string authorize(const std::string& boxUrl = "http://sanja-box.local") {
        const SpotifyAuthorization auth = core->startSpotifyAuthorization(boxUrl);
        EXPECT_EQ(auth.outcome, AuthOutcome::Ok);
        return queryOf(auth.url)["state"];
    }

    void connect(const std::string& code = "abc") {
        core->setSpotifyClientId(kClientId);
        ASSERT_EQ(core->finishSpotifyAuthorization(authorize(), code), CallbackOutcome::Connected);
    }
};

TEST_F(SpotifyConnect, FreshBoxHasNoClientId) {
    const SpotifyStatus status = core->spotifyStatus();

    EXPECT_EQ(status.state, State::NotConfigured);
    EXPECT_EQ(status.clientId, "");
}

TEST_F(SpotifyConnect, EnteredClientIdIsKeptAcrossReboots) {
    EXPECT_TRUE(core->setSpotifyClientId(kClientId));
    reboot();

    const SpotifyStatus status = core->spotifyStatus();
    EXPECT_EQ(status.state, State::NotConnected);
    EXPECT_EQ(status.clientId, kClientId);
}

TEST_F(SpotifyConnect, MalformedClientIdIsRejected) {
    EXPECT_FALSE(core->setSpotifyClientId(""));
    EXPECT_FALSE(core->setSpotifyClientId("0123456789abcdef"));                    // too short
    EXPECT_FALSE(core->setSpotifyClientId("0123456789abcdef0123456789abcdeg"));    // not hex
    EXPECT_FALSE(core->setSpotifyClientId("0123456789abcdef0123456789abcdef0"));   // too long
    EXPECT_EQ(core->spotifyStatus().state, State::NotConfigured);
}

TEST_F(SpotifyConnect, ConnectingNeedsAClientId) {
    EXPECT_EQ(core->startSpotifyAuthorization("http://sanja-box.local").outcome, AuthOutcome::NotConfigured);
}

TEST_F(SpotifyConnect, AuthorizationUsesPkceThroughTheRelay) {
    core->setSpotifyClientId(kClientId);

    const SpotifyAuthorization auth = core->startSpotifyAuthorization("http://sanja-box.local");

    ASSERT_EQ(auth.outcome, AuthOutcome::Ok);
    EXPECT_EQ(auth.url.rfind("https://accounts.spotify.com/authorize?", 0), 0u) << auth.url;
    auto query = queryOf(auth.url);
    EXPECT_EQ(query["response_type"], "code");
    EXPECT_EQ(query["client_id"], kClientId);
    EXPECT_EQ(query["redirect_uri"], "https%3A%2F%2Fstefan-sbg.github.io%2Fsanja-box%2Fcallback%2F");
    EXPECT_EQ(query["code_challenge_method"], "S256");
    // base64url without padding of the fake SHA-256 of the verifier "token1token2"
    EXPECT_EQ(query["code_challenge"], "c2hhMjU2KHRva2VuMXRva2VuMik");
    EXPECT_EQ(query["scope"],
              "user-read-playback-state%20user-modify-playback-state%20playlist-read-private%20"
              "playlist-read-collaborative");
    EXPECT_FALSE(query["state"].empty());
}

TEST_F(SpotifyConnect, StateTellsTheRelayWhereTheBoxIs) {
    core->setSpotifyClientId(kClientId);

    // The part after the dot is the box URL in base64url.
    const std::string local = authorize("http://sanja-box.local");
    EXPECT_EQ(local.substr(local.find('.') + 1), "aHR0cDovL3NhbmphLWJveC5sb2NhbA");
    const std::string ip = authorize("http://192.168.1.23");
    EXPECT_EQ(ip.substr(ip.find('.') + 1), "aHR0cDovLzE5Mi4xNjguMS4yMw");
    // Without a box URL the relay falls back to sanja-box.local.
    EXPECT_EQ(authorize("").find('.'), std::string::npos);
}

TEST_F(SpotifyConnect, BoxUrlMustBeAPlainHttpOrigin) {
    core->setSpotifyClientId(kClientId);

    for (const char* url : {"https://sanja-box.local", "http://sanja-box.local/pfad", "javascript:alert(1)",
                            "http://a b", "http://"}) {
        EXPECT_EQ(core->startSpotifyAuthorization(url).outcome, AuthOutcome::Invalid) << url;
    }
}

TEST_F(SpotifyConnect, MatchingCallbackConnectsWithTheVerifier) {
    core->setSpotifyClientId(kClientId);
    const std::string state = authorize();

    EXPECT_EQ(core->finishSpotifyAuthorization(state, "abc"), CallbackOutcome::Connected);

    ASSERT_EQ(spotify.calls.size(), 1u);
    EXPECT_EQ(spotify.calls[0], std::string("exchange ") + kClientId + " abc token1token2 " + kRelay);
    EXPECT_EQ(core->spotifyStatus().state, State::Connected);
    EXPECT_EQ(storage.spotify.refreshToken, "refresh-abc");
}

TEST_F(SpotifyConnect, ConnectionSurvivesReboots) {
    connect();
    reboot();

    EXPECT_EQ(core->spotifyStatus().state, State::Connected);
}

TEST_F(SpotifyConnect, CallbackWithWrongStateIsRejected) {
    core->setSpotifyClientId(kClientId);
    const std::string state = authorize();

    EXPECT_EQ(core->finishSpotifyAuthorization(state + "x", "abc"), CallbackOutcome::WrongState);
    EXPECT_EQ(core->finishSpotifyAuthorization("", "abc"), CallbackOutcome::WrongState);

    EXPECT_TRUE(spotify.calls.empty());
    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
}

TEST_F(SpotifyConnect, CallbackWithoutAnyAuthorizationIsRejected) {
    core->setSpotifyClientId(kClientId);

    EXPECT_EQ(core->finishSpotifyAuthorization("", ""), CallbackOutcome::WrongState);
    EXPECT_TRUE(spotify.calls.empty());
}

TEST_F(SpotifyConnect, StateCanBeUsedOnlyOnce) {
    core->setSpotifyClientId(kClientId);
    const std::string state = authorize();
    core->finishSpotifyAuthorization(state, "abc");

    EXPECT_EQ(core->finishSpotifyAuthorization(state, "def"), CallbackOutcome::WrongState);
    EXPECT_EQ(spotify.calls.size(), 1u);
}

TEST_F(SpotifyConnect, StateExpiresAfterTenMinutes) {
    core->setSpotifyClientId(kClientId);
    const std::string state = authorize();

    clock.now += 10 * kMinute + 1;

    EXPECT_EQ(core->finishSpotifyAuthorization(state, "abc"), CallbackOutcome::WrongState);
}

TEST_F(SpotifyConnect, OnlyTheLatestAuthorizationCounts) {
    core->setSpotifyClientId(kClientId);
    const std::string first = authorize();
    const std::string second = authorize();

    EXPECT_EQ(core->finishSpotifyAuthorization(first, "abc"), CallbackOutcome::WrongState);
    EXPECT_EQ(core->finishSpotifyAuthorization(second, "abc"), CallbackOutcome::Connected);
}

TEST_F(SpotifyConnect, CancellingAtSpotifyEndsTheAuthorization) {
    core->setSpotifyClientId(kClientId);
    const std::string state = authorize();

    // The relay forwards an error without a code.
    EXPECT_EQ(core->finishSpotifyAuthorization(state, ""), CallbackOutcome::Denied);
    EXPECT_EQ(core->finishSpotifyAuthorization(state, "abc"), CallbackOutcome::WrongState);
    EXPECT_TRUE(spotify.calls.empty());
}

TEST_F(SpotifyConnect, CodeRejectedBySpotifyFails) {
    core->setSpotifyClientId(kClientId);

    EXPECT_EQ(core->finishSpotifyAuthorization(authorize(), "ungueltig"), CallbackOutcome::Failed);
    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
}

TEST_F(SpotifyConnect, SpotifyUnreachableFails) {
    core->setSpotifyClientId(kClientId);
    spotify.unreachable = true;

    EXPECT_EQ(core->finishSpotifyAuthorization(authorize(), "abc"), CallbackOutcome::Failed);
    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
}

TEST_F(SpotifyConnect, DisconnectRemovesTheTokensButKeepsTheClientId) {
    connect();

    core->disconnectSpotify();

    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
    EXPECT_EQ(core->spotifyStatus().clientId, kClientId);
    EXPECT_EQ(storage.spotify.refreshToken, "");
    EXPECT_EQ(core->spotifyAccessToken(), std::nullopt);
    reboot();
    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
}

TEST_F(SpotifyConnect, AnotherClientIdDisconnects) {
    connect();

    core->setSpotifyClientId(kClientId);  // the same one again: nothing changes
    EXPECT_EQ(core->spotifyStatus().state, State::Connected);

    core->setSpotifyClientId("fedcba9876543210fedcba9876543210");
    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
    EXPECT_EQ(storage.spotify.refreshToken, "");
}

TEST_F(SpotifyConnect, AccessTokenOfTheConnectionIsUsedUntilItExpires) {
    connect();

    clock.now += 50 * kMinute;
    EXPECT_EQ(core->spotifyAccessToken(), "access-abc");
    EXPECT_EQ(spotify.refreshes, 0);
}

TEST_F(SpotifyConnect, ExpiredAccessTokenIsRefreshed) {
    connect();

    clock.now += 60 * kMinute;
    EXPECT_EQ(core->spotifyAccessToken(), "access-refreshed1");
    EXPECT_EQ(spotify.calls.back(), std::string("refresh ") + kClientId + " refresh-abc");
    EXPECT_EQ(core->spotifyAccessToken(), "access-refreshed1");
    EXPECT_EQ(spotify.refreshes, 1);
}

TEST_F(SpotifyConnect, AfterARebootTheStoredRefreshTokenIsUsed) {
    connect();
    reboot();

    EXPECT_EQ(core->spotifyAccessToken(), "access-refreshed1");
    EXPECT_EQ(spotify.calls.back(), std::string("refresh ") + kClientId + " refresh-abc");
}

TEST_F(SpotifyConnect, RotatedRefreshTokenIsStored) {
    connect();
    spotify.rotateTo = "refresh-neu";
    reboot();

    core->spotifyAccessToken();

    EXPECT_EQ(storage.spotify.refreshToken, "refresh-neu");
}

TEST_F(SpotifyConnect, RevokedAccessDisconnects) {
    connect();
    spotify.revoked = true;
    reboot();

    EXPECT_EQ(core->spotifyAccessToken(), std::nullopt);
    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
    EXPECT_EQ(storage.spotify.refreshToken, "");
}

TEST_F(SpotifyConnect, WithoutInternetTheConnectionStays) {
    connect();
    spotify.unreachable = true;
    reboot();

    EXPECT_EQ(core->spotifyAccessToken(), std::nullopt);
    EXPECT_EQ(core->spotifyStatus().state, State::Connected);
}

TEST_F(SpotifyConnect, NotConnectedHasNoAccessToken) {
    core->setSpotifyClientId(kClientId);

    EXPECT_EQ(core->spotifyAccessToken(), std::nullopt);
    EXPECT_TRUE(spotify.calls.empty());
}

// Without blocking: a task that must not hold the core while Spotify answers
// takes the refresh request, asks Spotify itself and hands back the answer.

TEST_F(SpotifyConnect, AValidAccessTokenIsGivenWithoutAskingSpotify) {
    connect();
    clock.now += 50 * kMinute;

    EXPECT_EQ(core->spotifyToken().accessToken, "access-abc");
    EXPECT_EQ(core->spotifyToken().refresh, std::nullopt);
}

TEST_F(SpotifyConnect, AnExpiredAccessTokenIsRefreshedByWhoeverAsks) {
    connect();
    clock.now += 60 * kMinute;
    EXPECT_EQ(core->spotifyToken().accessToken, std::nullopt);

    const auto request = core->spotifyToken().refresh;
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(request->clientId, kClientId);
    EXPECT_EQ(request->refreshToken, "refresh-abc");
    core->spotifyRefreshAnswered(*request, SpotifyTokenGrant{SpotifyTokenGrant::Outcome::Ok, "access-neu", "", 3600});

    EXPECT_EQ(core->spotifyToken().accessToken, "access-neu");
    EXPECT_TRUE(spotify.calls.size() == 1u);  // only the code exchange; the core did not ask Spotify itself
}

TEST_F(SpotifyConnect, ARejectedRefreshDisconnects) {
    connect();
    clock.now += 60 * kMinute;

    core->spotifyRefreshAnswered(*core->spotifyToken().refresh, SpotifyTokenGrant{SpotifyTokenGrant::Outcome::Rejected, {}, {}, 0});

    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
}

TEST_F(SpotifyConnect, ARefreshAnsweredAfterDisconnectingIsIgnored) {
    connect();
    clock.now += 60 * kMinute;
    const auto request = core->spotifyToken().refresh;

    core->disconnectSpotify();
    core->spotifyRefreshAnswered(*request, SpotifyTokenGrant{SpotifyTokenGrant::Outcome::Ok, "access-neu", "refresh-neu", 3600});

    EXPECT_EQ(core->spotifyStatus().state, State::NotConnected);
    EXPECT_EQ(core->spotifyToken().accessToken, std::nullopt);
}

TEST_F(SpotifyConnect, NotConnectedHasNothingToRefresh) {
    core->setSpotifyClientId(kClientId);

    EXPECT_EQ(core->spotifyToken().accessToken, std::nullopt);
    EXPECT_EQ(core->spotifyToken().refresh, std::nullopt);
}

}  // namespace
}  // namespace sanja
