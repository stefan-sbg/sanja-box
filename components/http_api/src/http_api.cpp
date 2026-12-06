#include "http_api/http_api.hpp"

#include <memory>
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
};

namespace {

struct Route {
    const char* method;
    const char* path;
    bool needsLogin;
    HttpResponse (HttpApi::*handler)(const HttpApi::Call&);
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
        {"GET", "/api/parents", true, &HttpApi::getParents},
        {"POST", "/api/parents", true, &HttpApi::addParent},
        {"GET", "/api/status", true, &HttpApi::getStatus},
    };

    const std::string path = request.path.substr(0, request.path.find('?'));
    for (const Route& route : kRoutes) {
        if (request.method != route.method || path != route.path) continue;
        const std::optional<std::string> parent = core_.parentOfSession(sessionToken(request.cookie));
        if (route.needsLogin && !parent) return unauthorized();
        return (this->*route.handler)(Call{request, parent});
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
    // Placeholder until the box measures its battery (power ticket).
    cJSON_AddNullToObject(body.get(), "battery");
    return json(200, body);
}

}  // namespace sanja
