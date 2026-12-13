#include "spotify_accounts.hpp"

#include <cctype>
#include <memory>

#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>

namespace {

constexpr const char* kTag = "spotify_accounts";
constexpr const char* kTokenUrl = "https://accounts.spotify.com/api/token";
constexpr int kTimeoutMs = 10000;
constexpr int kMaxResponse = 4096;  // a token response is well under 1 KB

using Outcome = sanja::SpotifyTokenGrant::Outcome;

std::string formEncode(const std::string& text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0x0f];
        }
    }
    return out;
}

struct ClientDeleter {
    void operator()(esp_http_client* client) const { esp_http_client_cleanup(client); }
};
struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};

std::string stringField(const cJSON* json, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(json, key);
    return cJSON_IsString(item) ? item->valuestring : "";
}

}  // namespace

sanja::SpotifyTokenGrant EspSpotifyAccounts::exchangeCode(const std::string& clientId, const std::string& code,
                                                          const std::string& codeVerifier,
                                                          const std::string& redirectUri) {
    return requestToken("grant_type=authorization_code&code=" + formEncode(code) +
                        "&redirect_uri=" + formEncode(redirectUri) + "&client_id=" + formEncode(clientId) +
                        "&code_verifier=" + formEncode(codeVerifier));
}

sanja::SpotifyTokenGrant EspSpotifyAccounts::refresh(const std::string& clientId, const std::string& refreshToken) {
    return requestToken("grant_type=refresh_token&refresh_token=" + formEncode(refreshToken) +
                        "&client_id=" + formEncode(clientId));
}

sanja::SpotifyTokenGrant EspSpotifyAccounts::requestToken(const std::string& form) {
    esp_http_client_config_t config = {};
    config.url = kTokenUrl;
    config.method = HTTP_METHOD_POST;
    config.timeout_ms = kTimeoutMs;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    std::unique_ptr<esp_http_client, ClientDeleter> client(esp_http_client_init(&config));
    if (!client) return {};
    esp_http_client_set_header(client.get(), "Content-Type", "application/x-www-form-urlencoded");

    esp_err_t err = esp_http_client_open(client.get(), form.size());
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "cannot reach Spotify: %s", esp_err_to_name(err));
        return {};
    }
    if (esp_http_client_write(client.get(), form.data(), form.size()) != static_cast<int>(form.size())) {
        ESP_LOGW(kTag, "sending the token request failed");
        return {};
    }
    esp_http_client_fetch_headers(client.get());
    const int status = esp_http_client_get_status_code(client.get());

    std::string body;
    char chunk[512];
    int n;
    while (body.size() < kMaxResponse && (n = esp_http_client_read(client.get(), chunk, sizeof(chunk))) > 0) {
        body.append(chunk, n);
    }
    esp_http_client_close(client.get());

    std::unique_ptr<cJSON, JsonDeleter> json(cJSON_ParseWithLength(body.data(), body.size()));
    if (status == 400 || status == 401) {
        // invalid_grant (code used or expired, refresh token revoked), invalid_client, ...
        ESP_LOGW(kTag, "Spotify rejected the token request (%d): %s", status, stringField(json.get(), "error").c_str());
        return {Outcome::Rejected, {}, {}, 0};
    }
    if (status != 200 || !json) {
        ESP_LOGW(kTag, "unexpected answer from Spotify: %d", status);
        return {};
    }

    sanja::SpotifyTokenGrant grant;
    grant.outcome = Outcome::Ok;
    grant.accessToken = stringField(json.get(), "access_token");
    grant.refreshToken = stringField(json.get(), "refresh_token");
    const cJSON* expiresIn = cJSON_GetObjectItemCaseSensitive(json.get(), "expires_in");
    grant.expiresInS = cJSON_IsNumber(expiresIn) ? static_cast<std::uint32_t>(expiresIn->valuedouble) : 3600;
    if (grant.accessToken.empty()) return {};
    return grant;
}
