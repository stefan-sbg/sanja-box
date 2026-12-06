#include "spotify_connection.hpp"

#include <cctype>

namespace sanja {

namespace {

constexpr std::uint32_t kAuthorizationValidMs = 10 * 60 * 1000;
// Refresh a minute before Spotify's access token expires.
constexpr std::uint32_t kExpiryMarginMs = 60 * 1000;
constexpr std::size_t kClientIdLength = 32;
constexpr std::size_t kMaxBoxUrlLength = 64;
constexpr const char* kAuthorizeUrl = "https://accounts.spotify.com/authorize";
// Control playback and read the names of the Child's playlists.
constexpr const char* kScopes =
    "user-read-playback-state user-modify-playback-state playlist-read-private playlist-read-collaborative";

bool isValidClientId(const std::string& clientId) {
    if (clientId.size() != kClientIdLength) return false;
    for (char c : clientId) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

// "http://" followed by a host name or IP address and an optional port:
// something the relay page can navigate back to, nothing else.
bool isValidBoxUrl(const std::string& url) {
    const std::string scheme = "http://";
    if (url.size() > kMaxBoxUrlLength || url.rfind(scheme, 0) != 0) return false;
    const std::string host = url.substr(scheme.size());
    const std::size_t colon = host.find(':');
    const std::string name = host.substr(0, colon);
    if (name.empty()) return false;
    for (char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-') return false;
    }
    if (colon == std::string::npos) return true;
    const std::string port = host.substr(colon + 1);
    if (port.empty() || port.size() > 5) return false;
    for (char c : port) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

std::string base64Url(const std::string& data) {
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    std::uint32_t buffer = 0;
    int bits = 0;
    for (unsigned char byte : data) {
        buffer = (buffer << 8) | byte;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out += kAlphabet[(buffer >> bits) & 0x3f];
        }
    }
    if (bits > 0) out += kAlphabet[(buffer << (6 - bits)) & 0x3f];
    return out;  // no padding
}

std::string percentEncode(const std::string& text) {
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

}  // namespace

SpotifyConnectionKeeper::SpotifyConnectionKeeper(Storage& storage, Crypto& crypto, Clock& clock,
                                                 SpotifyAccounts* accounts, SpotifySettings settings)
    : storage_(storage),
      crypto_(crypto),
      clock_(clock),
      accounts_(accounts),
      settings_(std::move(settings)),
      connection_(storage.loadSpotifyConnection()) {}

bool SpotifyConnectionKeeper::setClientId(const std::string& clientId) {
    if (!isValidClientId(clientId)) return false;
    if (clientId == connection_.clientId) return true;
    // Tokens belong to the developer app they were issued for.
    connection_ = SpotifyConnection{clientId, ""};
    pending_.reset();
    access_.reset();
    storage_.saveSpotifyConnection(connection_);
    return true;
}

SpotifyStatus SpotifyConnectionKeeper::status() const {
    SpotifyConnectionState state = SpotifyConnectionState::NotConfigured;
    if (!connection_.refreshToken.empty()) {
        state = SpotifyConnectionState::Connected;
    } else if (!connection_.clientId.empty()) {
        state = SpotifyConnectionState::NotConnected;
    }
    return {connection_.clientId, state};
}

SpotifyAuthorization SpotifyConnectionKeeper::startAuthorization(const std::string& boxUrl) {
    if (connection_.clientId.empty()) return {SpotifyAuthorization::Outcome::NotConfigured, {}};
    if (!boxUrl.empty() && !isValidBoxUrl(boxUrl)) return {SpotifyAuthorization::Outcome::Invalid, {}};

    // Two random tokens make a verifier of 64 characters from the allowed set.
    Pending pending{{}, crypto_.randomToken(), clock_.nowMs()};
    pending.verifier += crypto_.randomToken();
    pending.state = crypto_.randomToken();
    if (!boxUrl.empty()) pending.state += "." + base64Url(boxUrl);

    const std::string url = std::string(kAuthorizeUrl) + "?response_type=code&client_id=" +
                            percentEncode(connection_.clientId) +
                            "&redirect_uri=" + percentEncode(settings_.redirectUri) +
                            "&code_challenge_method=S256&code_challenge=" +
                            base64Url(crypto_.sha256(pending.verifier)) + "&state=" + percentEncode(pending.state) +
                            "&scope=" + percentEncode(kScopes);
    pending_ = std::move(pending);
    return {SpotifyAuthorization::Outcome::Ok, url};
}

SpotifyCallbackOutcome SpotifyConnectionKeeper::finishAuthorization(const std::string& state,
                                                                    const std::string& code) {
    if (!pending_ || state.empty() || state != pending_->state ||
        clock_.nowMs() - pending_->startedAtMs > kAuthorizationValidMs) {
        return SpotifyCallbackOutcome::WrongState;
    }
    const Pending pending = *pending_;
    pending_.reset();  // single use, whatever happens next
    if (code.empty()) return SpotifyCallbackOutcome::Denied;
    if (accounts_ == nullptr) return SpotifyCallbackOutcome::Failed;

    const SpotifyTokenGrant grant =
        accounts_->exchangeCode(connection_.clientId, code, pending.verifier, settings_.redirectUri);
    if (grant.outcome != SpotifyTokenGrant::Outcome::Ok || grant.refreshToken.empty()) {
        return SpotifyCallbackOutcome::Failed;
    }
    keep(grant);
    return SpotifyCallbackOutcome::Connected;
}

void SpotifyConnectionKeeper::disconnect() {
    pending_.reset();
    forgetTokens();
}

std::optional<std::string> SpotifyConnectionKeeper::accessToken() {
    if (auto token = validAccessToken()) return token;
    const auto request = refreshRequest();
    if (!request || accounts_ == nullptr) return std::nullopt;
    refreshAnswered(*request, accounts_->refresh(request->clientId, request->refreshToken));
    return validAccessToken();
}

std::optional<std::string> SpotifyConnectionKeeper::validAccessToken() const {
    if (connection_.refreshToken.empty() || !access_) return std::nullopt;
    if (clock_.nowMs() - access_->obtainedAtMs >= access_->validForMs) return std::nullopt;
    return access_->token;
}

std::optional<SpotifyConnection> SpotifyConnectionKeeper::refreshRequest() const {
    if (connection_.refreshToken.empty() || validAccessToken()) return std::nullopt;
    return connection_;
}

void SpotifyConnectionKeeper::refreshAnswered(const SpotifyConnection& request, const SpotifyTokenGrant& grant) {
    if (request.clientId != connection_.clientId || request.refreshToken != connection_.refreshToken ||
        connection_.refreshToken.empty()) {
        return;  // disconnected, reconnected or refreshed meanwhile
    }
    switch (grant.outcome) {
        case SpotifyTokenGrant::Outcome::Ok: keep(grant); break;
        case SpotifyTokenGrant::Outcome::Rejected: forgetTokens(); break;
        case SpotifyTokenGrant::Outcome::Unreachable: break;
    }
}

void SpotifyConnectionKeeper::keep(const SpotifyTokenGrant& grant) {
    const std::uint32_t validForMs = grant.expiresInS * 1000;
    access_ = AccessToken{grant.accessToken, clock_.nowMs(), validForMs > kExpiryMarginMs ? validForMs - kExpiryMarginMs : 0};
    // Spotify may rotate the refresh token; without a new one the old stays.
    if (!grant.refreshToken.empty() && grant.refreshToken != connection_.refreshToken) {
        connection_.refreshToken = grant.refreshToken;
        storage_.saveSpotifyConnection(connection_);
    }
}

void SpotifyConnectionKeeper::forgetTokens() {
    access_.reset();
    if (connection_.refreshToken.empty()) return;
    connection_.refreshToken.clear();
    storage_.saveSpotifyConnection(connection_);
}

}  // namespace sanja
