#include "spotify_web_api.hpp"

#include <cstring>
#include <memory>

#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <freertos/task.h>

namespace {

constexpr const char* kTag = "spotify_web_api";
constexpr const char* kApi = "https://api.spotify.com/v1";
constexpr int kTimeoutMs = 10000;
constexpr int kMaxResponse = 16 * 1024;  // the device list
constexpr int kDeviceAttempts = 15;      // ~15 s for the receiver to log in and show up
constexpr std::size_t kMaxUri = 64;      // "spotify:playlist:" + 22

struct ClientDeleter {
    void operator()(esp_http_client* client) const { esp_http_client_cleanup(client); }
};
struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

struct Response {
    int status = 0;  // 0: no answer
    std::string body;
};

Response call(esp_http_client_method_t method, const std::string& url, const std::string& token,
                 const std::string& body = {}) {
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = method;
    config.timeout_ms = kTimeoutMs;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    std::unique_ptr<esp_http_client, ClientDeleter> client(esp_http_client_init(&config));
    if (!client) return {};
    const std::string authorization = "Bearer " + token;
    esp_http_client_set_header(client.get(), "Authorization", authorization.c_str());
    if (!body.empty()) esp_http_client_set_header(client.get(), "Content-Type", "application/json");

    if (esp_http_client_open(client.get(), body.size()) != ESP_OK) return {};
    if (!body.empty() &&
        esp_http_client_write(client.get(), body.data(), body.size()) != static_cast<int>(body.size())) {
        return {};
    }
    esp_http_client_fetch_headers(client.get());
    Response response;
    response.status = esp_http_client_get_status_code(client.get());
    char chunk[512];
    int n;
    while (response.body.size() < kMaxResponse &&
           (n = esp_http_client_read(client.get(), chunk, sizeof(chunk))) > 0) {
        response.body.append(chunk, n);
    }
    esp_http_client_close(client.get());
    return response;
}

bool ok(const Response& response) { return response.status >= 200 && response.status < 300; }

}  // namespace

struct EspSpotifyWebApi::Request {
    std::uint32_t playId;
    char contextUri[kMaxUri + 1];
    sanja::Position from;
};

esp_err_t EspSpotifyWebApi::start(EventSink sink, TokenSource tokens) {
    sink_ = sink;
    tokens_ = std::move(tokens);
    requests_ = xQueueCreate(2, sizeof(Request));
    if (requests_ == nullptr) return ESP_ERR_NO_MEM;
    // TLS needs a big stack; it writes no flash, so it may live in PSRAM,
    // but the default internal stack keeps it simple.
    return xTaskCreatePinnedToCore(&EspSpotifyWebApi::taskEntry, "spotify_api", 8192, this, 3, nullptr, 0) == pdPASS
               ? ESP_OK
               : ESP_FAIL;
}

void EspSpotifyWebApi::startContext(const sanja::SpotifyStart& start) {
    Request request{start.playId, {}, start.from};
    std::strncpy(request.contextUri, start.contextUri.c_str(), kMaxUri);
    receiver_.startRequested(start.playId);
    if (requests_ == nullptr || xQueueSend(requests_, &request, 0) != pdTRUE) {
        ESP_LOGW(kTag, "busy, cannot start %s", request.contextUri);
        if (sink_ != nullptr) sink_(sanja::SpotifyStartFailed{start.playId});
    }
}

void EspSpotifyWebApi::taskEntry(void* arg) { static_cast<EspSpotifyWebApi*>(arg)->run(); }

void EspSpotifyWebApi::run() {
    Request request;
    for (;;) {
        if (xQueueReceive(requests_, &request, portMAX_DELAY) != pdTRUE) continue;
        // Only the latest start matters: a Card placed meanwhile replaces it.
        Request newer;
        while (xQueueReceive(requests_, &newer, 0) == pdTRUE) {
            if (sink_ != nullptr) sink_(sanja::SpotifyStartFailed{request.playId});
            request = newer;
        }
        if (!play(request) && sink_ != nullptr) sink_(sanja::SpotifyStartFailed{request.playId});
    }
}

bool EspSpotifyWebApi::play(const Request& request) {
    const auto token = tokens_ ? tokens_() : std::nullopt;
    if (!token) {
        ESP_LOGW(kTag, "no access token for the Child's Spotify Account");
        return false;
    }
    const auto device = deviceId(*token);
    if (!device) {
        ESP_LOGW(kTag, "the receiver is not among the Spotify Connect devices (not logged in?)");
        return false;
    }

    Json body(cJSON_CreateObject());
    cJSON_AddStringToObject(body.get(), "context_uri", request.contextUri);
    cJSON* offset = cJSON_AddObjectToObject(body.get(), "offset");
    cJSON_AddNumberToObject(offset, "position", request.from.trackIndex);
    cJSON_AddNumberToObject(body.get(), "position_ms", request.from.offsetMs);
    char* text = cJSON_PrintUnformatted(body.get());
    const std::string json = text != nullptr ? text : "{}";
    cJSON_free(text);

    if (!receiver_.startingContext(sanja::SpotifyStart{request.playId, request.contextUri, request.from})) {
        ESP_LOGI(kTag, "%s is no longer wanted", request.contextUri);
        return false;
    }
    const std::string deviceQuery = "device_id=" + *device;
    const Response played = call(HTTP_METHOD_PUT, std::string(kApi) + "/me/player/play?" + deviceQuery, *token, json);
    if (!ok(played)) {
        ESP_LOGW(kTag, "Spotify did not start %s (%d): %s", request.contextUri, played.status, played.body.c_str());
        return false;
    }
    receiver_.contextStarted(request.playId);
    // Before the requests below, which take another second or two: until it
    // is told, the core cannot pause.
    if (sink_ != nullptr) sink_(sanja::SpotifyStarted{request.playId});
    // The Context's original order: no shuffle, no repeat. Failing that is
    // not worth a red flash; the Context plays.
    if (!ok(call(HTTP_METHOD_PUT, std::string(kApi) + "/me/player/shuffle?state=false&" + deviceQuery, *token))) {
        ESP_LOGW(kTag, "cannot turn shuffle off");
    }
    if (!ok(call(HTTP_METHOD_PUT, std::string(kApi) + "/me/player/repeat?state=off&" + deviceQuery, *token))) {
        ESP_LOGW(kTag, "cannot turn repeat off");
    }
    return true;
}

// The receiver's id among the Child's Spotify Connect devices, by its name.
std::optional<std::string> EspSpotifyWebApi::deviceId(const std::string& token) {
    for (int attempt = 0; attempt < kDeviceAttempts; ++attempt) {
        if (attempt > 0) vTaskDelay(pdMS_TO_TICKS(1000));
        const Response devices = call(HTTP_METHOD_GET, std::string(kApi) + "/me/player/devices", token);
        if (devices.status == 0 || devices.status == 401) return std::nullopt;  // offline or token refused
        if (!ok(devices)) continue;
        Json json(cJSON_ParseWithLength(devices.body.data(), devices.body.size()));
        const cJSON* device = nullptr;
        cJSON_ArrayForEach(device, cJSON_GetObjectItemCaseSensitive(json.get(), "devices")) {
            const cJSON* name = cJSON_GetObjectItemCaseSensitive(device, "name");
            const cJSON* id = cJSON_GetObjectItemCaseSensitive(device, "id");
            if (cJSON_IsString(name) && cJSON_IsString(id) &&
                std::strcmp(name->valuestring, SpotifyReceiverAdapter::kDeviceName) == 0) {
                return std::string(id->valuestring);
            }
        }
    }
    return std::nullopt;
}
