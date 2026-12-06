#pragma once

#include <string>

#include "box_core/ports.hpp"

// SpotifyAccounts port: token requests to https://accounts.spotify.com/api/token
// over TLS (esp_http_client with the ESP-IDF certificate bundle). PKCE, so
// no client secret. Blocks the calling task until Spotify answers or the
// request times out.
class EspSpotifyAccounts : public sanja::SpotifyAccounts {
public:
    sanja::SpotifyTokenGrant exchangeCode(const std::string& clientId, const std::string& code,
                                          const std::string& codeVerifier, const std::string& redirectUri) override;
    sanja::SpotifyTokenGrant refresh(const std::string& clientId, const std::string& refreshToken) override;

private:
    sanja::SpotifyTokenGrant requestToken(const std::string& form);
};
