#include "http_api/http_api.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#include <optional>
#include <vector>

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

// The value of a query parameter, percent-decoded; empty if missing.
std::string queryParam(const std::string& path, const std::string& name) {
    std::size_t start = path.find('?');
    while (start != std::string::npos) {
        ++start;
        const std::size_t end = path.find('&', start);
        const std::string pair = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        start = end;
        if (pair.rfind(name + "=", 0) != 0) continue;
        std::string value;
        for (std::size_t i = name.size() + 1; i < pair.size(); ++i) {
            if (pair[i] == '%' && i + 2 < pair.size() && std::isxdigit(static_cast<unsigned char>(pair[i + 1])) &&
                std::isxdigit(static_cast<unsigned char>(pair[i + 2]))) {
                value += static_cast<char>(std::stoi(pair.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                value += pair[i] == '+' ? ' ' : pair[i];
            }
        }
        return value;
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

// A body that arrived whole, read as a stream.
class StringSource : public ByteSource {
public:
    explicit StringSource(const std::string& bytes) : bytes_(bytes) {}
    std::size_t size() const override { return bytes_.size(); }
    long read(char* buffer, std::size_t capacity) override {
        const std::size_t n = std::min(capacity, bytes_.size() - position_);
        std::memcpy(buffer, bytes_.data() + position_, n);
        position_ += n;
        return static_cast<long>(n);
    }

private:
    const std::string& bytes_;
    std::size_t position_ = 0;
};

// Reads a streamed body into memory; false if it is larger than maxBytes or
// breaks off.
bool readWhole(ByteSource& source, std::size_t maxBytes, std::string& body) {
    if (source.size() > maxBytes) return false;
    body.resize(source.size());
    std::size_t received = 0;
    while (received < body.size()) {
        const long n = source.read(body.data() + received, body.size() - received);
        if (n <= 0) return false;
        received += static_cast<std::size_t>(n);
    }
    return true;
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// "Bobo%20Siebenschl%C3%A4fer" -> "Bobo Siebenschläfer"; nothing if malformed.
std::optional<std::string> percentDecode(const std::string& text) {
    std::string decoded;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            decoded += text[i];
            continue;
        }
        if (i + 2 >= text.size()) return std::nullopt;
        const int high = hexValue(text[i + 1]);
        const int low = hexValue(text[i + 2]);
        if (high < 0 || low < 0) return std::nullopt;
        decoded += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return decoded;
}

std::vector<std::string> segments(const std::string& path) {
    std::vector<std::string> parts;
    std::size_t start = 1;  // after the leading '/'
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        parts.push_back(path.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

// Matches a path against a route pattern whose "{}" segments are parameters;
// fills params with them, decoded.
bool matchPath(const char* pattern, const std::string& path, std::vector<std::string>& params) {
    const auto want = segments(pattern);
    const auto have = segments(path);
    if (want.size() != have.size()) return false;
    params.clear();
    for (std::size_t i = 0; i < want.size(); ++i) {
        if (want[i] == "{}") {
            const auto decoded = percentDecode(have[i]);
            if (!decoded || decoded->empty()) return false;
            params.push_back(*decoded);
        } else if (want[i] != have[i]) {
            return false;
        }
    }
    return true;
}

const char* sdErrorCode(SdOutcome outcome) {
    switch (outcome) {
        case SdOutcome::Invalid: return "invalid";
        case SdOutcome::NotFound: return "not-found";
        case SdOutcome::Exists: return "exists";
        case SdOutcome::NoSpace: return "no-space";
        default: return "sd-error";
    }
}

int sdErrorStatus(SdOutcome outcome) {
    switch (outcome) {
        case SdOutcome::Invalid: return 400;
        case SdOutcome::NotFound: return 404;
        case SdOutcome::Exists: return 409;
        case SdOutcome::NoSpace: return 507;
        default: return 500;
    }
}

HttpResponse sdError(SdOutcome outcome) { return error(sdErrorStatus(outcome), sdErrorCode(outcome)); }

HttpResponse named(int status, const std::string& name) {
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "name", name.c_str());
    return json(status, body);
}

// A UID of 4, 7 or 10 bytes in hex (any case); nothing otherwise.
std::optional<CardUid> uidOf(const std::string& hex) {
    const std::size_t length = hex.size() / 2;
    if (hex.size() % 2 != 0 || (length != 4 && length != 7 && length != 10)) return std::nullopt;
    std::uint8_t bytes[CardUid::kMaxLength];
    for (std::size_t i = 0; i < length; ++i) {
        const int high = hexValue(hex[2 * i]);
        const int low = hexValue(hex[2 * i + 1]);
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

// What a resource handler gets: the request, if its session is valid the
// Parent it belongs to, the decoded path parameters, and the body: whole in
// request.body, or for a streaming route as a stream.
struct HttpApi::Call {
    const HttpRequest& request;
    const std::optional<std::string>& parent;
    const std::vector<std::string>& params;  // the "{}" segments of the route, decoded
    ByteSource* body;  // streaming routes only
    const std::string& segment;  // the first parameter, or empty
};

namespace {

enum class Body { Whole, Streamed };

struct Route {
    const char* method;
    const char* path;  // "{}" segments are path parameters
    bool needsLogin;
    HttpResponse (HttpApi::*handler)(const HttpApi::Call&);
    Body body = Body::Whole;
};

}  // namespace

HttpResponse HttpApi::handle(const HttpRequest& request) {
    // Every call except session state, login and first run needs a login.
    static const Route kRoutes[] = {
        {"GET", "/api/session", false, &HttpApi::getSession},
        {"POST", "/api/session", false, &HttpApi::login},
        {"DELETE", "/api/session", true, &HttpApi::logout},
        {"POST", "/api/session/first-run", false, &HttpApi::firstRun},
        {"GET", "/api/wifi", true, &HttpApi::getWifi},
        {"POST", "/api/wifi/networks", true, &HttpApi::addNetwork},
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
        {"PUT", "/api/cards/{}", true, &HttpApi::putCard},
        {"DELETE", "/api/cards/{}", true, &HttpApi::deleteCard},
        {"GET", "/api/sd/folders", true, &HttpApi::getSdFolders},
        {"GET", "/api/sd", true, &HttpApi::getSd},
        {"POST", "/api/sd/folders", true, &HttpApi::createSdFolder},
        {"GET", "/api/sd/folders/{}", true, &HttpApi::getSdFolder},
        {"DELETE", "/api/sd/folders/{}", true, &HttpApi::deleteSdFolder},
        {"PUT", "/api/sd/folders/{}/files/{}", true, &HttpApi::uploadSdFile, Body::Streamed},
        {"DELETE", "/api/sd/folders/{}/files/{}", true, &HttpApi::deleteSdFile},
    };

    const std::string path = request.path.substr(0, request.path.find('?'));
    std::vector<std::string> params;
    for (const Route& route : kRoutes) {
        if (request.method != route.method || !matchPath(route.path, path, params)) continue;
        const std::string segment = params.empty() ? "" : params.front();
        const std::optional<std::string> parent = core_.parentOfSession(sessionToken(request.cookie));
        if (route.needsLogin && !parent) return unauthorized();

        if (route.body == Body::Streamed) {
            StringSource whole(request.body);
            ByteSource* body = request.bodySource != nullptr ? request.bodySource : &whole;
            return (this->*route.handler)(Call{request, parent, params, body, segment});
        }
        if (request.bodySource != nullptr) {
            HttpRequest buffered = request;
            buffered.bodySource = nullptr;
            if (!readWhole(*request.bodySource, kMaxBodyBytes, buffered.body)) return error(413, "too-large");
            return (this->*route.handler)(Call{buffered, parent, params, nullptr, segment});
        }
        if (request.body.size() > kMaxBodyBytes) return error(413, "too-large");
        return (this->*route.handler)(Call{request, parent, params, nullptr, segment});
    }
    return notFound();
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

HttpResponse HttpApi::getSd(const Call&) {
    Json body(cJSON_CreateObject());
    cJSON* folders = cJSON_AddArrayToObject(body.get(), "folders");
    for (const auto& summary : core_.sdFolderSummaries()) {
        cJSON* folder = cJSON_CreateObject();
        cJSON_AddStringToObject(folder, "name", summary.name.c_str());
        cJSON_AddNumberToObject(folder, "tracks", static_cast<double>(summary.tracks));
        cJSON_AddItemToArray(folders, folder);
    }
    cJSON_AddNumberToObject(body.get(), "freeBytes", static_cast<double>(core_.sdFreeBytes()));
    return json(200, body);
}

HttpResponse HttpApi::createSdFolder(const Call& call) {
    const auto name = field(parseObject(call.request.body), "name");
    if (!name) return invalid();
    const SdOutcome outcome = core_.createSdFolder(*name);
    return outcome == SdOutcome::Ok ? named(201, *name) : sdError(outcome);
}

HttpResponse HttpApi::getSdFolder(const Call& call) {
    const std::string& name = call.params[0];
    const auto files = core_.sdFolderFiles(name);
    if (!files) return notFound();
    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "name", name.c_str());
    cJSON* list = cJSON_AddArrayToObject(body.get(), "files");
    for (const auto& file : *files) {
        cJSON* entry = cJSON_CreateObject();
        cJSON_AddStringToObject(entry, "name", file.c_str());
        cJSON_AddItemToArray(list, entry);
    }
    return json(200, body);
}

HttpResponse HttpApi::deleteSdFolder(const Call& call) {
    const SdOutcome outcome = core_.deleteSdFolder(call.params[0]);
    return outcome == SdOutcome::Ok ? noContent() : sdError(outcome);
}

HttpResponse HttpApi::uploadSdFile(const Call& call) {
    const std::string& file = call.params[1];
    const SdOutcome outcome = core_.uploadSdFile(call.params[0], file, *call.body);
    return outcome == SdOutcome::Ok ? named(201, file) : sdError(outcome);
}

HttpResponse HttpApi::deleteSdFile(const Call& call) {
    const SdOutcome outcome = core_.deleteSdFile(call.params[0], call.params[1]);
    return outcome == SdOutcome::Ok ? noContent() : sdError(outcome);
}

}  // namespace sanja
