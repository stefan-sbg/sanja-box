#include "http_api/http_api.hpp"

#include <cstdint>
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
        {"GET", "/api/settings", true, &HttpApi::getSettings},
        {"PUT", "/api/settings", true, &HttpApi::putSettings},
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
