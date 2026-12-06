#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "box_core/configuration.hpp"
#include "box_core/ports.hpp"
#include "box_core/settings.hpp"

namespace sanja {

// The connection to the Child's Spotify Account (ADR 0002): Authorization
// Code with PKCE. The box makes the verifier and the state; Spotify redirects
// to the relay page on GitHub Pages, which forwards code and state to the box.
// The state is single-use, expires after ten minutes and also carries the
// box URL for the relay ("<random>.<base64url(boxUrl)>"). The Client ID and
// the refresh token are kept in Storage; the access token only in RAM.
class SpotifyConnectionKeeper {
public:
    SpotifyConnectionKeeper(Storage& storage, Crypto& crypto, Clock& clock, SpotifyAccounts* accounts,
                            SpotifySettings settings);

    bool setClientId(const std::string& clientId);
    SpotifyStatus status() const;
    const std::string& redirectUri() const { return settings_.redirectUri; }
    SpotifyAuthorization startAuthorization(const std::string& boxUrl);
    SpotifyCallbackOutcome finishAuthorization(const std::string& state, const std::string& code);
    void disconnect();
    std::optional<std::string> accessToken();
    std::optional<std::string> validAccessToken() const;
    std::optional<SpotifyConnection> refreshRequest() const;
    void refreshAnswered(const SpotifyConnection& request, const SpotifyTokenGrant& grant);

private:
    struct Pending {
        std::string state;
        std::string verifier;
        std::uint32_t startedAtMs;
    };
    struct AccessToken {
        std::string token;
        std::uint32_t obtainedAtMs;
        std::uint32_t validForMs;
    };

    void keep(const SpotifyTokenGrant& grant);
    void forgetTokens();

    Storage& storage_;
    Crypto& crypto_;
    Clock& clock_;
    SpotifyAccounts* accounts_;
    SpotifySettings settings_;
    SpotifyConnection connection_;
    std::optional<Pending> pending_;
    std::optional<AccessToken> access_;
};

}  // namespace sanja
