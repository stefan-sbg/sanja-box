#include "spotify_receiver.hpp"

#include <map>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <mdns.h>

#include <BellLogger.h>
#include <CSpotContext.h>
#include <LoginBlob.h>
#include <SpircHandler.h>
#include <TrackPlayer.h>

namespace {

constexpr const char* kTag = "spotify_receiver";
constexpr int kSampleRate = 44100;          // cspot decodes Ogg Vorbis to 44.1 kHz, 16-bit stereo
constexpr std::uint32_t kStackSize = 32 * 1024;  // TLS and protobuf; in PSRAM
constexpr std::uint32_t kRetryMs = 30 * 1000;    // logging in again after a failure
constexpr std::uint32_t kProgressEveryMs = 500;
constexpr std::size_t kMaxZeroconfBody = 4096;

using EventType = cspot::SpircHandler::EventType;

// "a=1&b=x%2By" -> {a: 1, b: x+y}
std::map<std::string, std::string> formFields(const std::string& body) {
    auto decode = [](const std::string& text) {
        std::string out;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '+') {
                out += ' ';
            } else if (text[i] == '%' && i + 2 < text.size()) {
                out += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                out += text[i];
            }
        }
        return out;
    };
    std::map<std::string, std::string> fields;
    std::size_t start = 0;
    while (start < body.size()) {
        std::size_t end = body.find('&', start);
        if (end == std::string::npos) end = body.size();
        const std::string pair = body.substr(start, end - start);
        const std::size_t eq = pair.find('=');
        if (eq != std::string::npos) fields[decode(pair.substr(0, eq))] = decode(pair.substr(eq + 1));
        start = end + 1;
    }
    return fields;
}

// NVS writes disable the flash cache, so they must not run on a task whose
// stack is in PSRAM (the receiver's): a short-lived helper task saves.
struct SaveJob {
    std::function<void(const std::string&)> save;
    std::string json;
};

void saveTask(void* arg) {
    std::unique_ptr<SaveJob> job(static_cast<SaveJob*>(arg));
    job->save(job->json);
    job.reset();
    vTaskDelete(nullptr);
}

}  // namespace

esp_err_t SpotifyReceiverAdapter::start(EventSink sink, CredentialsLoader load, CredentialsSaver save) {
    sink_ = sink;
    load_ = std::move(load);
    save_ = std::move(save);
    wake_ = xSemaphoreCreateBinary();
    if (wake_ == nullptr) return ESP_ERR_NO_MEM;
    // cspot logs through bell's global logger, which is null until set:
    // its first log line would crash the box.
    if (bell::bellGlobalLogger == nullptr) bell::setDefaultLogger();

    mdns_txt_item_t txt[] = {{"VERSION", "1.0"}, {"CPath", "/spotify_info"}, {"Stack", "SP"}};
    mdns_service_add(kDeviceName, "_spotify-connect", "_tcp", 80, txt, 3);

    auto* stack = static_cast<StackType_t*>(heap_caps_malloc(kStackSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    auto* tcb = static_cast<StaticTask_t*>(heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (stack == nullptr || tcb == nullptr) return ESP_ERR_NO_MEM;
    if (xTaskCreateStaticPinnedToCore(&SpotifyReceiverAdapter::taskEntry, "spotify_rx", kStackSize, this, 4, stack,
                                      tcb, 0) == nullptr) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

void SpotifyReceiverAdapter::setAppCredentials(const std::string& clientId, const std::string& clientSecret) {
    std::lock_guard<std::mutex> lock(mutex_);
    clientId_ = clientId;
    clientSecret_ = clientSecret;
}

std::vector<httpd_uri_t> SpotifyReceiverAdapter::zeroconfHandlers() {
    return {
        {.uri = "/spotify_info", .method = HTTP_GET, .handler = &SpotifyReceiverAdapter::onZeroconfGet, .user_ctx = this},
        {.uri = "/spotify_info", .method = HTTP_POST, .handler = &SpotifyReceiverAdapter::onZeroconfPost, .user_ctx = this},
    };
}

esp_err_t SpotifyReceiverAdapter::onZeroconfGet(httpd_req_t* req) {
    auto* self = static_cast<SpotifyReceiverAdapter*>(req->user_ctx);
    std::string info;
    {
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (!self->blob_) self->blob_ = std::make_shared<cspot::LoginBlob>(kDeviceName);
        info = self->blob_->buildZeroconfInfo();
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, info.data(), info.size());
}

esp_err_t SpotifyReceiverAdapter::onZeroconfPost(httpd_req_t* req) {
    auto* self = static_cast<SpotifyReceiverAdapter*>(req->user_ctx);
    if (req->content_len > kMaxZeroconfBody) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, nullptr);
    std::string body(req->content_len, '\0');
    std::size_t received = 0;
    while (received < body.size()) {
        const int n = httpd_req_recv(req, body.data() + received, body.size() - received);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) return ESP_FAIL;
        received += n;
    }
    auto fields = formFields(body);
    {
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (!self->blob_) self->blob_ = std::make_shared<cspot::LoginBlob>(kDeviceName);
        try {
            self->blob_->loadZeroconfQuery(fields);
            self->zeroconfBlob_ = self->blob_;
        } catch (const std::exception& e) {
            ESP_LOGW(kTag, "unusable ZeroConf login: %s", e.what());
        }
    }
    xSemaphoreGive(static_cast<SemaphoreHandle_t>(self->wake_));
    static constexpr char kOk[] = R"({"status":101,"spotifyError":0,"statusString":"ERROR-OK"})";
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, kOk, sizeof(kOk) - 1);
}

void SpotifyReceiverAdapter::taskEntry(void* arg) { static_cast<SpotifyReceiverAdapter*>(arg)->run(); }

// Logs in with the ZeroConf answer or the stored credentials, then serves
// the Spotify session until it ends; tries again when asked or after a while.
void SpotifyReceiverAdapter::run() {
    for (;;) {
        xSemaphoreTake(static_cast<SemaphoreHandle_t>(wake_), pdMS_TO_TICKS(kRetryMs));
        std::shared_ptr<cspot::LoginBlob> blob;
        bool fromZeroconf = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (zeroconfBlob_) {
                blob = std::move(zeroconfBlob_);
                fromZeroconf = true;
            }
        }
        if (!blob) {
            const std::string stored = load_ ? load_() : std::string();
            if (stored.empty()) continue;  // not paired yet: wait for the Spotify app
            blob = std::make_shared<cspot::LoginBlob>(kDeviceName);
            try {
                blob->loadJson(stored);
            } catch (const std::exception& e) {
                ESP_LOGW(kTag, "stored credentials unusable: %s", e.what());
                continue;
            }
        }
        if (!login(blob, fromZeroconf)) continue;

        try {
            while (registered_.load()) context_->session->handlePacket();
        } catch (const std::exception& e) {
            ESP_LOGW(kTag, "Spotify session ended: %s", e.what());
        }
        registered_ = false;
    }
}

bool SpotifyReceiverAdapter::login(std::shared_ptr<cspot::LoginBlob> blob, bool fromZeroconf) {
    try {
        auto context = cspot::Context::createFromBlob(blob);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            context->config.clientId = clientId_;
            context->config.clientSecret = clientSecret_;
        }
        context->session->connectWithRandomAp();
        const auto token = context->session->authenticate(blob);
        if (token.empty()) {
            ESP_LOGW(kTag, "Spotify refused the login");
            return false;
        }
        if (fromZeroconf && save_) {
            auto* job = new SaveJob{save_, context->getCredentialsJson()};
            if (xTaskCreate(&saveTask, "spotify_save", 4096, job, 2, nullptr) != pdPASS) delete job;
        }
        context->session->startTask();
        auto handler = std::make_shared<cspot::SpircHandler>(context);
        handler->subscribeToMercury();
        handler->getTrackPlayer()->setDataCallback(
            [this](std::uint8_t* data, std::size_t bytes, std::string_view identifier) {
                return onPcm(data, bytes, std::string(identifier));
            });
        handler->setEventHandler([this](std::unique_ptr<cspot::SpircHandler::Event> event) {
            std::uint32_t value = 0;
            std::uint32_t durationMs = 0;
            if (const auto* number = std::get_if<int>(&event->data)) value = static_cast<std::uint32_t>(*number);
            if (const auto* flag = std::get_if<bool>(&event->data)) value = *flag ? 1 : 0;
            if (const auto* info = std::get_if<cspot::TrackInfo>(&event->data)) durationMs = info->duration;
            onEvent(static_cast<int>(event->eventType), value, durationMs);
        });
        {
            std::lock_guard<std::mutex> lock(mutex_);
            context_ = context;
            handler_ = handler;
        }
        registered_ = true;
        ESP_LOGI(kTag, "logged in to Spotify as Spotify Connect device \"%s\"", kDeviceName);
        return true;
    } catch (const std::exception& e) {
        ESP_LOGW(kTag, "cannot log in to Spotify: %s", e.what());
        return false;
    }
}

void SpotifyReceiverAdapter::onEvent(int type, std::uint32_t value, std::uint32_t durationMs) {
    switch (static_cast<EventType>(type)) {
        case EventType::TRACK_INFO: durationMs_ = durationMs; break;
        case EventType::PLAYBACK_START:
        case EventType::SEEK:
            baseMs_ = value;
            frames_ = 0;
            break;
        case EventType::PLAY_PAUSE: paused_ = value != 0; break;
        case EventType::NEXT: step_ = 1; break;
        case EventType::PREV: step_ = -1; break;
        case EventType::DEPLETED:
            if (!stopped_.load() && sink_ != nullptr) sink_(sanja::SpotifyContextEnded{});
            break;
        case EventType::DISC: {
            // Another device took over the Child's Spotify Account; cspot
            // has stopped its track player. Nothing reaches the speaker
            // until the Web API starts a Context on the box again.
            const bool wasPlaying = !stopped_.exchange(true);
            paused_ = true;
            if (wasPlaying && sink_ != nullptr) sink_(sanja::SpotifyTakenOver{});
            break;
        }
        default: break;
    }
}

// cspot's decoded audio: 16-bit stereo at 44.1 kHz. Returns how much was
// taken; nothing while paused, so cspot waits.
std::size_t SpotifyReceiverAdapter::onPcm(std::uint8_t* data, std::size_t bytes, const std::string& identifier) {
    if (paused_.load() || stopped_.load()) {
        vTaskDelay(pdMS_TO_TICKS(20));
        return 0;
    }
    if (identifier != identifier_) {
        // A new track reaches the speaker.
        identifier_ = identifier;
        if (firstTrack_.exchange(false)) {
            // trackIndex_ is where the Context was started
        } else {
            trackIndex_ += step_.exchange(1);
            if (trackIndex_ < 0) trackIndex_ = 0;
            baseMs_ = 0;
        }
        frames_ = 0;
        reportedMs_ = 0;
        std::shared_ptr<cspot::SpircHandler> handler;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            handler = handler_;
        }
        if (handler) handler->notifyAudioReachedPlayback(identifier);
        report();
    }
    const std::size_t frames = bytes / (2 * sizeof(std::int16_t));
    audio_.writePcm(reinterpret_cast<std::int16_t*>(data), frames, kSampleRate);
    frames_ += frames;
    const auto elapsedMs = static_cast<std::uint32_t>(baseMs_ + frames_ * 1000 / kSampleRate);
    if (elapsedMs - reportedMs_ >= kProgressEveryMs) report();
    return frames * 2 * sizeof(std::int16_t);
}

void SpotifyReceiverAdapter::report() {
    const auto elapsedMs = static_cast<std::uint32_t>(baseMs_ + frames_ * 1000 / kSampleRate);
    reportedMs_ = elapsedMs;
    if (sink_ != nullptr) {
        sink_(sanja::SpotifyTrackPlaying{static_cast<std::uint32_t>(trackIndex_.load()), elapsedMs, durationMs_});
    }
}

void SpotifyReceiverAdapter::startingContext(std::uint32_t trackIndex) {
    trackIndex_ = static_cast<std::int32_t>(trackIndex);
    step_ = 1;
    firstTrack_ = true;
    paused_ = false;
    stopped_ = false;
}

void SpotifyReceiverAdapter::registerDevice() {
    if (wake_ != nullptr) xSemaphoreGive(static_cast<SemaphoreHandle_t>(wake_));
}

namespace {
template <typename Action>
void withHandler(std::mutex& mutex, const std::shared_ptr<cspot::SpircHandler>& handler, Action action) {
    std::shared_ptr<cspot::SpircHandler> current;
    {
        std::lock_guard<std::mutex> lock(mutex);
        current = handler;
    }
    if (!current) return;
    try {
        action(*current);
    } catch (const std::exception& e) {
        ESP_LOGW(kTag, "Spotify command failed: %s", e.what());
    }
}
}  // namespace

void SpotifyReceiverAdapter::pause() {
    paused_ = true;
    withHandler(mutex_, handler_, [](cspot::SpircHandler& h) { h.setPause(true); });
}

void SpotifyReceiverAdapter::resume() {
    paused_ = false;
    stopped_ = false;
    withHandler(mutex_, handler_, [](cspot::SpircHandler& h) { h.setPause(false); });
}

void SpotifyReceiverAdapter::next() {
    step_ = 1;
    withHandler(mutex_, handler_, [](cspot::SpircHandler& h) { h.nextSong(); });
}

void SpotifyReceiverAdapter::previous() {
    step_ = -1;
    withHandler(mutex_, handler_, [](cspot::SpircHandler& h) { h.previousSong(); });
}

void SpotifyReceiverAdapter::restartTrack() {
    withHandler(mutex_, handler_, [this](cspot::SpircHandler& h) {
        h.getTrackPlayer()->seekMs(0);
        h.updatePositionMs(0);
        baseMs_ = 0;
        frames_ = 0;
    });
}

void SpotifyReceiverAdapter::stop() {
    stopped_ = true;
    paused_ = true;
    withHandler(mutex_, handler_, [](cspot::SpircHandler& h) { h.setPause(true); });
}
