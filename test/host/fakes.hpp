#pragma once

// Fake ports for the clock, LED, Wi-Fi and crypto in host tests. The
// Storage fake (Positions and configuration) is in fake_playback.hpp.

#include <cstdint>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja::fakes {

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

class FakeNetwork : public NetworkPort {
public:
    void openSetupAccessPoint() override { accessPointOpen = true; }
    void closeSetupAccessPoint() override { accessPointOpen = false; }
    void join(const std::vector<WifiNetwork>& networks) override { joining.push_back(networks); }

    bool accessPointOpen = false;
    std::vector<std::vector<WifiNetwork>> joining;  // every join() call
};

// Deterministic stand-in: tokens count up, the "hash" is readable.
class FakeCrypto : public Crypto {
public:
    std::string randomToken() override { return "token" + std::to_string(++counter); }
    std::string hashPassword(const std::string& password, const std::string& salt) override {
        return "hash(" + salt + ":" + password + ")";
    }
    std::string sha256(const std::string& data) override { return "sha256(" + data + ")"; }
    int counter = 0;
};

// Spotify's accounts service. Every code is accepted, except "ungueltig",
// which Spotify rejects; tokens are named after the code. Records each call.
class FakeSpotifyAccounts : public SpotifyAccounts {
public:
    SpotifyTokenGrant exchangeCode(const std::string& clientId, const std::string& code,
                                   const std::string& codeVerifier, const std::string& redirectUri) override {
        calls.push_back("exchange " + clientId + " " + code + " " + codeVerifier + " " + redirectUri);
        if (unreachable) return {SpotifyTokenGrant::Outcome::Unreachable, {}, {}, 0};
        if (code == "ungueltig") return {SpotifyTokenGrant::Outcome::Rejected, {}, {}, 0};
        return {SpotifyTokenGrant::Outcome::Ok, "access-" + code, "refresh-" + code, 3600};
    }
    SpotifyTokenGrant refresh(const std::string& clientId, const std::string& refreshToken) override {
        calls.push_back("refresh " + clientId + " " + refreshToken);
        if (unreachable) return {SpotifyTokenGrant::Outcome::Unreachable, {}, {}, 0};
        if (revoked) return {SpotifyTokenGrant::Outcome::Rejected, {}, {}, 0};
        ++refreshes;
        return {SpotifyTokenGrant::Outcome::Ok, "access-refreshed" + std::to_string(refreshes), rotateTo, 3600};
    }

    bool unreachable = false;
    bool revoked = false;       // refresh tokens are rejected (access revoked by the Child's account)
    std::string rotateTo;       // the new refresh token a refresh returns; empty: none
    int refreshes = 0;
    std::vector<std::string> calls;
};

}  // namespace sanja::fakes
