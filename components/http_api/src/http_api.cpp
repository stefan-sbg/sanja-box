#include "http_api/http_api.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>
#include <optional>

#include "cJSON.h"

namespace sanja {

namespace {

constexpr const char* kSessionCookie = "session";
// The session cookie lasts about a year, so the home-screen app stays logged in.
constexpr const char* kCookieAttributes = "; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict";
constexpr const char* kClearCookie = "session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict";

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

HttpResponse json(int status, const Json& body) {
    HttpResponse response;
    response.status = status;
    char* text = cJSON_PrintUnformatted(body.get());
    response.body = text;
    cJSON_free(text);
    return response;
}

HttpResponse error(int status, const char* code) {
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "error", code);
    return json(status, body);
}

HttpResponse noContent() {
    HttpResponse response;
    response.status = 204;
    return response;
}

HttpResponse invalid() { return error(400, "invalid"); }
HttpResponse unauthorized() { return error(401, "unauthorized"); }
HttpResponse notFound() { return error(404, "not-found"); }

// The value of the session cookie in a Cookie header ("a=1; session=xyz").
std::string sessionToken(const std::string& cookieHeader) {
    std::size_t start = 0;
    while (start < cookieHeader.size()) {
        std::size_t end = cookieHeader.find(';', start);
        if (end == std::string::npos) end = cookieHeader.size();
        std::string pair = cookieHeader.substr(start, end - start);
        const std::size_t first = pair.find_first_not_of(' ');
        pair = first == std::string::npos ? "" : pair.substr(first);
        const std::string prefix = std::string(kSessionCookie) + "=";
        if (pair.rfind(prefix, 0) == 0) return pair.substr(prefix.size());
        start = end + 1;
    }
    return "";
}

// Reads string fields from a JSON object body; nothing if the body is not
// an object or a field is missing or not a string.
std::optional<std::string> field(const Json& body, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(body.get(), key);
    if (!cJSON_IsString(item)) return std::nullopt;
    return std::string(item->valuestring);
}

// Reads a whole-number field within 0..max; nothing if it is missing, not a
// number, fractional or out of range.
std::optional<std::uint16_t> integer(const Json& body, const char* key, std::uint16_t max) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(body.get(), key);
    if (!cJSON_IsNumber(item)) return std::nullopt;
    const double value = item->valuedouble;
    if (value < 0 || value > max || value != static_cast<double>(static_cast<std::uint16_t>(value))) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(value);
}

Json parseObject(const std::string& body) {
    Json parsed(cJSON_ParseWithLength(body.c_str(), body.size()));
    if (!cJSON_IsObject(parsed.get())) return nullptr;
    return parsed;
}

const char* networkStateName(NetworkState state) {
    switch (state) {
        case NetworkState::NotConfigured: return "not-configured";
        case NetworkState::Connecting: return "connecting";
        case NetworkState::Connected: return "connected";
        case NetworkState::Failed: return "failed";
    }
    return "failed";
}

const char* playStateName(NowPlaying::State state) {
    switch (state) {
        case NowPlaying::State::Stopped: return "stopped";
        case NowPlaying::State::Playing: return "playing";
        case NowPlaying::State::Paused: return "paused";
    }
    return "stopped";
}

// Percent-decodes text; in a query, "+" stands for a space too.
std::string percentDecoded(const std::string& text, bool plusIsSpace) {
    std::string value;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
            value += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            value += plusIsSpace && text[i] == '+' ? ' ' : text[i];
        }
    }
    return value;
}

// The value of a query parameter, percent-decoded; empty if missing.
std::string queryParam(const std::string& path, const std::string& name) {
    std::size_t start = path.find('?');
    while (start != std::string::npos) {
        ++start;
        const std::size_t end = path.find('&', start);
        const std::string pair = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        start = end;
        if (pair.rfind(name + "=", 0) != 0) continue;
        return percentDecoded(pair.substr(name.size() + 1), true);
    }
    return "";
}

const char* spotifyConnectionName(SpotifyConnectionState state) {
    switch (state) {
        case SpotifyConnectionState::NotConfigured: return "not-configured";
        case SpotifyConnectionState::NotConnected: return "not-connected";
        case SpotifyConnectionState::Connected: return "connected";
    }
    return "not-configured";
}

const char* spotifyCallbackName(SpotifyCallbackOutcome outcome) {
    switch (outcome) {
        case SpotifyCallbackOutcome::Connected: return "connected";
        case SpotifyCallbackOutcome::WrongState: return "wrong-state";
        case SpotifyCallbackOutcome::Denied: return "denied";
        case SpotifyCallbackOutcome::Failed: return "failed";
    }
    return "failed";
}

// --- Cards ---

constexpr const char* kExportFormat = "sanja-box-cards";
constexpr int kExportVersion = 1;

// A Card's UID as upper-case hex without separators, e.g. "04A1B2C3D4E580".
std::string hexOf(const CardUid& uid) {
    std::string hex;
    char byte[3];
    for (std::size_t i = 0; i < uid.length(); ++i) {
        std::snprintf(byte, sizeof(byte), "%02X", uid.data()[i]);
        hex += byte;
    }
    return hex;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// A UID of 4, 7 or 10 bytes in hex (any case); nothing otherwise.
std::optional<CardUid> uidOf(const std::string& hex) {
    const std::size_t length = hex.size() / 2;
    if (hex.size() % 2 != 0 || (length != 4 && length != 7 && length != 10)) return std::nullopt;
    std::uint8_t bytes[CardUid::kMaxLength];
    for (std::size_t i = 0; i < length; ++i) {
        const int high = hexDigit(hex[2 * i]);
        const int low = hexDigit(hex[2 * i + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        bytes[i] = static_cast<std::uint8_t>(high * 16 + low);
    }
    return CardUid(bytes, length);
}

// {"type": "sd-folder", "path": "/Bobo"}. A Spotify Context is
// {"type": "spotify", "uri": "spotify:album:..."}; it cannot be assigned yet.
cJSON* contentJson(const Content& content) {
    cJSON* json = cJSON_CreateObject();
    if (const auto* folder = std::get_if<SdFolder>(&content)) {
        cJSON_AddStringToObject(json, "type", "sd-folder");
        cJSON_AddStringToObject(json, "path", folder->path.c_str());
    } else {
        cJSON_AddStringToObject(json, "type", "spotify");
        cJSON_AddStringToObject(json, "uri", std::get<SpotifyContext>(content).uri.c_str());
    }
    return json;
}

std::optional<Content> contentOf(const cJSON* json) {
    const cJSON* type = cJSON_GetObjectItemCaseSensitive(json, "type");
    const cJSON* path = cJSON_GetObjectItemCaseSensitive(json, "path");
    if (cJSON_IsString(type) && std::string(type->valuestring) == "sd-folder" && cJSON_IsString(path)) {
        return Content{SdFolder{path->valuestring}};
    }
    return std::nullopt;
}

// {"uid", "name", "content"}: a Card as exported.
cJSON* cardJson(const Card& card) {
    cJSON* json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "uid", hexOf(card.uid).c_str());
    cJSON_AddStringToObject(json, "name", card.name.c_str());
    cJSON_AddItemToObject(json, "content", contentJson(card.content));
    return json;
}

// A Card as listed for the Web App: as exported, plus "missing".
cJSON* cardStatusJson(const CardStatus& status) {
    cJSON* json = cardJson(status.card);
    cJSON_AddBoolToObject(json, "missing", status.contentMissing);
    return json;
}

// The name and Content of a Card from a JSON object; nothing if malformed.
std::optional<Card> cardOf(const cJSON* json, const CardUid& uid) {
    const cJSON* name = cJSON_GetObjectItemCaseSensitive(json, "name");
    const auto content = contentOf(cJSON_GetObjectItemCaseSensitive(json, "content"));
    if (!cJSON_IsString(name) || !content) return std::nullopt;
    return Card{uid, name->valuestring, *content};
}

HttpResponse loggedIn(int status, const SessionResult& result, const std::string& parent) {
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "parent", parent.c_str());
    HttpResponse response = json(status, body);
    response.setCookie = std::string(kSessionCookie) + "=" + result.token + kCookieAttributes;
    return response;
}

}  // namespace

// What a resource handler gets: the request and, if its session is valid,
// the Parent it belongs to.
struct HttpApi::Call {
    const HttpRequest& request;
    const std::optional<std::string>& parent;
    const std::string& segment;  // what the "*" of the route matched
};

struct HttpApi::Route {
    const char* method;
    const char* path;  // a trailing "*" matches one more path segment
    bool needsLogin;
    HttpResponse (HttpApi::*handler)(const HttpApi::Call&);
    bool streamsBody = false;  // an upload: the body comes as a stream
};

const HttpApi::Route* HttpApi::findRoute(const std::string& method, const std::string& pathAndQuery,
                                         std::string* segment) {
    // Every call except session state, login and first run needs a login.
    static const Route kRoutes[] = {
        {"GET", "/api/session", false, &HttpApi::getSession},
        {"POST", "/api/session", false, &HttpApi::login},
        {"DELETE", "/api/session", true, &HttpApi::logout},
        {"POST", "/api/session/first-run", false, &HttpApi::firstRun},
        {"GET", "/api/wifi", true, &HttpApi::getWifi},
        {"POST", "/api/wifi/networks", true, &HttpApi::addNetwork},
        {"DELETE", "/api/wifi/networks/*", true, &HttpApi::deleteNetwork},
        {"GET", "/api/parents", true, &HttpApi::getParents},
        {"POST", "/api/parents", true, &HttpApi::addParent},
        {"DELETE", "/api/parents/*", true, &HttpApi::deleteParent},
        {"GET", "/api/status", true, &HttpApi::getStatus},
        {"GET", "/api/spotify", true, &HttpApi::getSpotify},
        {"DELETE", "/api/spotify", true, &HttpApi::disconnectSpotify},
        {"PUT", "/api/spotify/client-id", true, &HttpApi::setSpotifyClientId},
        {"POST", "/api/spotify/authorize", true, &HttpApi::authorizeSpotify},
        // Reached from the relay page, often in a browser without the
        // session cookie (iOS home-screen apps keep their own): the single-use
        // state authenticates it.
        {"GET", "/api/spotify/callback", false, &HttpApi::spotifyCallback},
        {"GET", "/api/cards", true, &HttpApi::getCards},
        {"GET", "/api/cards/learning", true, &HttpApi::getLearning},
        {"POST", "/api/cards/learning", true, &HttpApi::startLearning},
        {"DELETE", "/api/cards/learning", true, &HttpApi::stopLearning},
        {"GET", "/api/cards/export", true, &HttpApi::exportCards},
        {"POST", "/api/cards/import", true, &HttpApi::importCards},
        {"PUT", "/api/cards/*", true, &HttpApi::putCard},
        {"DELETE", "/api/cards/*", true, &HttpApi::deleteCard},
        {"GET", "/api/sd/folders", true, &HttpApi::getSdFolders},
        {"GET", "/api/firmware", true, &HttpApi::getFirmware},
        {"POST", "/api/firmware", true, &HttpApi::uploadFirmware, true},
        {"GET", "/api/settings", true, &HttpApi::getSettings},
        {"PUT", "/api/settings", true, &HttpApi::putSettings},
    };

    const std::string path = pathAndQuery.substr(0, pathAndQuery.find('?'));
    for (const Route& route : kRoutes) {
        if (method != route.method) continue;
        std::string matched;
        const std::string routePath = route.path;
        if (routePath.back() == '*') {
            const std::string prefix = routePath.substr(0, routePath.size() - 1);
            if (path.rfind(prefix, 0) != 0) continue;
            matched = path.substr(prefix.size());
            if (matched.empty() || matched.find('/') != std::string::npos) continue;
        } else if (path != routePath) {
            continue;
        }
        if (segment != nullptr) *segment = matched;
        return &route;
    }
    return nullptr;
}

bool HttpApi::streamsBody(const std::string& method, const std::string& path) {
    const Route* route = findRoute(method, path, nullptr);
    return route != nullptr && route->streamsBody;
}

HttpResponse HttpApi::handle(const HttpRequest& request) {
    std::string segment;
    const Route* route = findRoute(request.method, request.path, &segment);
    if (route == nullptr) return notFound();
    const std::optional<std::string> parent = core_.parentOfSession(sessionToken(request.cookie));
    if (route->needsLogin && !parent) return unauthorized();
    return (this->*route->handler)(Call{request, parent, segment});
}

HttpResponse HttpApi::getSession(const Call& call) {
    Json body(cJSON_CreateObject());
    cJSON_AddBoolToObject(body.get(), "firstRun", core_.isFirstRun());
    cJSON_AddBoolToObject(body.get(), "loggedIn", call.parent.has_value());
    if (call.parent) cJSON_AddStringToObject(body.get(), "parent", call.parent->c_str());
    return json(200, body);
}

HttpResponse HttpApi::login(const Call& call) {
    const Json body = parseObject(call.request.body);
    const auto name = field(body, "name");
    const auto password = field(body, "password");
    if (!name || !password) return invalid();
    const SessionResult result = core_.login(*name, *password);
    if (result.outcome != SessionResult::Outcome::Ok) return error(401, "wrong-credentials");
    return loggedIn(200, result, *name);
}

HttpResponse HttpApi::logout(const Call& call) {
    core_.logout(sessionToken(call.request.cookie));
    HttpResponse response = noContent();
    response.setCookie = kClearCookie;
    return response;
}

HttpResponse HttpApi::firstRun(const Call& call) {
    if (!core_.isFirstRun()) return error(409, "already-set-up");
    const Json body = parseObject(call.request.body);
    const auto name = field(body, "name");
    const auto password = field(body, "password");
    if (!name || !password) return invalid();
    const SessionResult result = core_.createFirstParent(*name, *password);
    switch (result.outcome) {
        case SessionResult::Outcome::Ok: return loggedIn(201, result, *name);
        case SessionResult::Outcome::AlreadySetUp: return error(409, "already-set-up");
        default: return invalid();
    }
}

HttpResponse HttpApi::getWifi(const Call&) {
    const NetworkStatus status = core_.networkStatus();
    Json body(cJSON_CreateObject());
    cJSON* networks = cJSON_AddArrayToObject(body.get(), "networks");
    for (const auto& ssid : core_.savedNetworks()) {
        cJSON* network = cJSON_CreateObject();
        cJSON_AddStringToObject(network, "ssid", ssid.c_str());
        cJSON_AddItemToArray(networks, network);
    }
    cJSON_AddStringToObject(body.get(), "state", networkStateName(status.state));
    cJSON_AddBoolToObject(body.get(), "accessPoint", status.setupAccessPointOpen);
    return json(200, body);
}

HttpResponse HttpApi::addNetwork(const Call& call) {
    const Json body = parseObject(call.request.body);
    const auto ssid = field(body, "ssid");
    const auto password = field(body, "password");
    if (!ssid || !password) return invalid();
    switch (core_.addNetwork(*ssid, *password)) {
        case AddNetworkOutcome::Ok: {
            Json created(cJSON_CreateObject());
            cJSON_AddStringToObject(created.get(), "ssid", ssid->c_str());
            return json(201, created);
        }
        case AddNetworkOutcome::Full: return error(409, "full");
        case AddNetworkOutcome::Invalid: break;
    }
    return invalid();
}

// The segment is the SSID, percent-encoded.
HttpResponse HttpApi::deleteNetwork(const Call& call) {
    switch (core_.deleteNetwork(percentDecoded(call.segment, false))) {
        case DeleteNetworkOutcome::Ok: return noContent();
        case DeleteNetworkOutcome::NotFound: break;
    }
    return notFound();
}

HttpResponse HttpApi::getParents(const Call&) {
    Json body(cJSON_CreateObject());
    cJSON* parents = cJSON_AddArrayToObject(body.get(), "parents");
    for (const auto& name : core_.parentNames()) {
        cJSON* parent = cJSON_CreateObject();
        cJSON_AddStringToObject(parent, "name", name.c_str());
        cJSON_AddItemToArray(parents, parent);
    }
    return json(200, body);
}

HttpResponse HttpApi::addParent(const Call& call) {
    const Json body = parseObject(call.request.body);
    const auto name = field(body, "name");
    const auto password = field(body, "password");
    if (!name || !password) return invalid();
    switch (core_.addParent(*name, *password)) {
        case AddParentOutcome::Ok: {
            Json created(cJSON_CreateObject());
            cJSON_AddStringToObject(created.get(), "name", name->c_str());
            return json(201, created);
        }
        case AddParentOutcome::Full: return error(409, "full");
        case AddParentOutcome::NameTaken: return error(409, "name-taken");
        case AddParentOutcome::Invalid: break;
    }
    return invalid();
}

// The segment is the Parent's name, percent-encoded. Deleting one's own
// account logs out: its sessions end, and the cookie is cleared.
HttpResponse HttpApi::deleteParent(const Call& call) {
    const std::string name = percentDecoded(call.segment, false);
    switch (core_.deleteParent(name)) {
        case DeleteParentOutcome::Ok: {
            HttpResponse response = noContent();
            if (name == *call.parent) response.setCookie = kClearCookie;
            return response;
        }
        case DeleteParentOutcome::LastParent: return error(409, "last-parent");
        case DeleteParentOutcome::NotFound: break;
    }
    return notFound();
}

HttpResponse HttpApi::getFirmware(const Call&) {
    if (firmware_ == nullptr) return notFound();
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "version", firmware_->runningVersion().c_str());
    return json(200, body);
}

HttpResponse HttpApi::uploadFirmware(const Call& call) {
    if (firmware_ == nullptr) return notFound();
    FirmwareUpdate& firmware = *firmware_;
    const std::size_t size = call.request.contentLength;
    HttpResponse accepted;
    accepted.status = 100;  // never sent: what receiveBody returns replaces it
    accepted.receiveBody = [&firmware, size](ByteSource& body) {
        const InstallResult result = firmware.install(size, body);
        switch (result.outcome) {
            case InstallOutcome::Ok: {
                Json installed(cJSON_CreateObject());
                cJSON_AddStringToObject(installed.get(), "version", result.version.c_str());
                return json(202, installed);
            }
            case InstallOutcome::NotFirmware: return error(400, "not-firmware");
            case InstallOutcome::Incomplete: return error(400, "incomplete");
            case InstallOutcome::TooLarge: return error(413, "too-large");
            case InstallOutcome::Broken: return error(422, "broken");
            case InstallOutcome::Restarting: return error(409, "restarting");
            case InstallOutcome::Failed: break;
        }
        return error(500, "failed");
    };
    return accepted;
}

HttpResponse HttpApi::getSpotify(const Call&) {
    const SpotifyStatus status = core_.spotifyStatus();
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "clientId", status.clientId.c_str());
    cJSON_AddStringToObject(body.get(), "connection", spotifyConnectionName(status.state));
    cJSON_AddStringToObject(body.get(), "redirectUri", core_.spotifyRedirectUri().c_str());
    return json(200, body);
}

HttpResponse HttpApi::setSpotifyClientId(const Call& call) {
    const Json body = parseObject(call.request.body);
    const auto clientId = field(body, "clientId");
    if (!clientId || !core_.setSpotifyClientId(*clientId)) return invalid();
    return getSpotify(call);
}

HttpResponse HttpApi::authorizeSpotify(const Call& call) {
    const Json body = parseObject(call.request.body);
    if (!body) return invalid();
    const cJSON* boxUrlItem = cJSON_GetObjectItemCaseSensitive(body.get(), "boxUrl");
    if (boxUrlItem != nullptr && !cJSON_IsString(boxUrlItem)) return invalid();
    const auto boxUrl = field(body, "boxUrl");
    const SpotifyAuthorization auth = core_.startSpotifyAuthorization(boxUrl.value_or(""));
    switch (auth.outcome) {
        case SpotifyAuthorization::Outcome::Ok: {
            Json result(cJSON_CreateObject());
            cJSON_AddStringToObject(result.get(), "url", auth.url.c_str());
            return json(200, result);
        }
        case SpotifyAuthorization::Outcome::NotConfigured: return error(409, "not-configured");
        case SpotifyAuthorization::Outcome::Invalid: break;
    }
    return invalid();
}

HttpResponse HttpApi::getStatus(const Call&) {
    const NowPlaying now = core_.nowPlaying();
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "state", playStateName(now.state));
    if (now.state == NowPlaying::State::Stopped) {
        cJSON_AddNullToObject(body.get(), "card");
        cJSON_AddNullToObject(body.get(), "track");
    } else {
        cJSON* card = cJSON_AddObjectToObject(body.get(), "card");
        cJSON_AddStringToObject(card, "name", now.cardName.c_str());
        cJSON* track = cJSON_AddObjectToObject(body.get(), "track");
        cJSON_AddStringToObject(track, "name", now.trackName.c_str());
        cJSON_AddNumberToObject(track, "number", now.trackNumber);
        cJSON_AddNumberToObject(track, "count", now.trackCount);
        cJSON_AddNumberToObject(track, "elapsedMs", now.elapsedMs);
        cJSON_AddNumberToObject(track, "durationMs", now.durationMs);
    }
    if (const auto percent = core_.batteryPercent()) {
        cJSON* battery = cJSON_AddObjectToObject(body.get(), "battery");
        cJSON_AddNumberToObject(battery, "percent", *percent);
    } else {
        cJSON_AddNullToObject(body.get(), "battery");
    }
    return json(200, body);
}

HttpResponse HttpApi::spotifyCallback(const Call& call) {
    const std::string& path = call.request.path;
    // Spotify sends error=... instead of a code when the Parent cancels.
    const std::string code = queryParam(path, "error").empty() ? queryParam(path, "code") : "";
    const SpotifyCallbackOutcome outcome = core_.finishSpotifyAuthorization(queryParam(path, "state"), code);
    // Back to the Web App, which shows the outcome.
    HttpResponse response;
    response.status = 302;
    response.location = std::string("/?spotify=") + spotifyCallbackName(outcome);
    return response;
}

HttpResponse HttpApi::disconnectSpotify(const Call&) {
    core_.disconnectSpotify();
    return noContent();
}

HttpResponse HttpApi::getCards(const Call&) {
    Json body(cJSON_CreateObject());
    cJSON* cards = cJSON_AddArrayToObject(body.get(), "cards");
    for (const CardStatus& status : core_.cards()) cJSON_AddItemToArray(cards, cardStatusJson(status));
    return json(200, body);
}

HttpResponse HttpApi::putCard(const Call& call) {
    const auto uid = uidOf(call.segment);
    const Json body = parseObject(call.request.body);
    if (!uid || !body) return invalid();
    const auto card = cardOf(body.get(), *uid);
    if (!card) return invalid();
    const CardChange change = core_.saveCard(*card);
    if (change == CardChange::Full) return error(409, "full");
    if (change == CardChange::Invalid) return invalid();
    for (const CardStatus& status : core_.cards()) {
        if (status.card.uid != *uid) continue;
        Json saved(cardStatusJson(status));
        return json(change == CardChange::Created ? 201 : 200, saved);
    }
    return notFound();
}

HttpResponse HttpApi::deleteCard(const Call& call) {
    const auto uid = uidOf(call.segment);
    if (!uid || !core_.deleteCard(*uid)) return notFound();
    return noContent();
}

HttpResponse HttpApi::getLearning(const Call&) {
    const LearningStatus learning = core_.learning();
    Json body(cJSON_CreateObject());
    switch (learning.state) {
        case LearningState::Off: cJSON_AddStringToObject(body.get(), "state", "off"); break;
        case LearningState::Waiting: cJSON_AddStringToObject(body.get(), "state", "waiting"); break;
        case LearningState::Placed:
            cJSON_AddStringToObject(body.get(), "state", "placed");
            cJSON_AddStringToObject(body.get(), "uid", hexOf(learning.uid).c_str());
            if (learning.knownName) {
                cJSON_AddStringToObject(body.get(), "name", learning.knownName->c_str());
            } else {
                cJSON_AddNullToObject(body.get(), "name");
            }
            break;
    }
    return json(200, body);
}

HttpResponse HttpApi::startLearning(const Call& call) {
    core_.startLearning();
    return getLearning(call);
}

HttpResponse HttpApi::stopLearning(const Call&) {
    core_.stopLearning();
    return noContent();
}

HttpResponse HttpApi::exportCards(const Call&) {
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "format", kExportFormat);
    cJSON_AddNumberToObject(body.get(), "version", kExportVersion);
    cJSON* cards = cJSON_AddArrayToObject(body.get(), "cards");
    for (const CardStatus& status : core_.cards()) cJSON_AddItemToArray(cards, cardJson(status.card));
    return json(200, body);
}

HttpResponse HttpApi::importCards(const Call& call) {
    const Json body = parseObject(call.request.body);
    const cJSON* items = cJSON_GetObjectItemCaseSensitive(body.get(), "cards");
    if (!cJSON_IsArray(items)) return invalid();
    std::vector<Card> cards;
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, items) {
        const cJSON* uidText = cJSON_GetObjectItemCaseSensitive(item, "uid");
        const auto uid = cJSON_IsString(uidText) ? uidOf(uidText->valuestring) : std::nullopt;
        const auto card = uid ? cardOf(item, *uid) : std::nullopt;
        if (!card) return invalid();
        cards.push_back(*card);
    }
    switch (core_.importCards(cards)) {
        case CardChange::Full: return error(409, "full");
        case CardChange::Invalid: return invalid();
        default: break;
    }
    Json imported(cJSON_CreateObject());
    cJSON_AddNumberToObject(imported.get(), "imported", static_cast<double>(cards.size()));
    return json(200, imported);
}

HttpResponse HttpApi::getSdFolders(const Call&) {
    Json body(cJSON_CreateObject());
    cJSON* folders = cJSON_AddArrayToObject(body.get(), "folders");
    for (const std::string& path : core_.sdFolders()) {
        cJSON* folder = cJSON_CreateObject();
        cJSON_AddStringToObject(folder, "path", path.c_str());
        cJSON_AddItemToArray(folders, folder);
    }
    return json(200, body);
}

HttpResponse HttpApi::getSettings(const Call&) {
    const Settings settings = core_.settings();
    Json body(cJSON_CreateObject());
    cJSON_AddNumberToObject(body.get(), "startVolume", settings.volume.startVolume);
    cJSON_AddNumberToObject(body.get(), "speakerMaxVolume", settings.volume.speakerMaxVolume);
    cJSON_AddNumberToObject(body.get(), "headphoneMaxVolume", settings.volume.headphoneMaxVolume);
    cJSON_AddNumberToObject(body.get(), "maxVolume", kMaxVolume);
    cJSON_AddNumberToObject(body.get(), "ledBrightness", settings.led.brightnessPercent);
    cJSON_AddNumberToObject(body.get(), "autoOffMinutes", settings.power.autoOffMinutes);
    if (const auto battery = core_.batteryPercent()) {
        cJSON_AddNumberToObject(body.get(), "batteryPercent", *battery);
    } else {
        cJSON_AddNullToObject(body.get(), "batteryPercent");
    }
    return json(200, body);
}

HttpResponse HttpApi::putSettings(const Call& call) {
    const Json body = parseObject(call.request.body);
    const auto startVolume = integer(body, "startVolume", 255);
    const auto speakerMaxVolume = integer(body, "speakerMaxVolume", 255);
    const auto headphoneMaxVolume = integer(body, "headphoneMaxVolume", 255);
    const auto ledBrightness = integer(body, "ledBrightness", 255);
    const auto autoOffMinutes = integer(body, "autoOffMinutes", 0xFFFF);
    if (!startVolume || !speakerMaxVolume || !headphoneMaxVolume || !ledBrightness || !autoOffMinutes) {
        return invalid();
    }
    Settings settings = core_.settings();
    settings.volume.startVolume = static_cast<std::uint8_t>(*startVolume);
    settings.volume.speakerMaxVolume = static_cast<std::uint8_t>(*speakerMaxVolume);
    settings.volume.headphoneMaxVolume = static_cast<std::uint8_t>(*headphoneMaxVolume);
    settings.led.brightnessPercent = static_cast<std::uint8_t>(*ledBrightness);
    settings.power.autoOffMinutes = *autoOffMinutes;
    if (core_.updateSettings(settings) != UpdateSettingsOutcome::Ok) return invalid();
    return getSettings(call);
}

}  // namespace sanja
