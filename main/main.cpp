// Firmware entry point: wires the hardware adapters to the Box Core.
// Adapters post events into one queue; this task feeds them to the core,
// together with a TimeTick every few milliseconds. The web server calls the
// core from its own task, so every call into the core holds coreMutex.

#include <mutex>
#include <type_traits>

#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "board.hpp"
#include "audio_output.hpp"
#include "audio_player.hpp"
#include "box_core/box_core.hpp"
#include "buttons.hpp"
#include "card_reader.hpp"
#include "encoder.hpp"
#include "headphone_jack.hpp"
#include "crypto.hpp"
#include "http_api/http_api.hpp"
#include "led_ring.hpp"
#include "nvs_storage.hpp"
#include "port_expander.hpp"
#include "sd_card.hpp"
#include "seed_cards.hpp"
#include "web_server.hpp"
#include "wifi.hpp"

namespace {

constexpr const char* kTag = "sanja_box";
constexpr TickType_t kTickPeriod = pdMS_TO_TICKS(20);
constexpr UBaseType_t kEventQueueLength = 16;

static_assert(std::is_trivially_copyable_v<sanja::Event>, "events are copied through a FreeRTOS queue");

class SystemClock : public sanja::Clock {
public:
    std::uint32_t nowMs() const override { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }
};

// An upload's body that lets go of the Box Core while it waits for the
// network, so Cards, buttons and playback keep working during long uploads
// (BoxCore::uploadSdFile allows this).
class CoreFreeWhileReceiving : public sanja::ByteSource {
public:
    CoreFreeWhileReceiving(sanja::ByteSource& body, std::unique_lock<std::mutex>& coreLock)
        : body_(body), coreLock_(coreLock) {}
    std::size_t size() const override { return body_.size(); }
    long read(char* buffer, std::size_t capacity) override {
        coreLock_.unlock();
        const long n = body_.read(buffer, capacity);
        coreLock_.lock();
        return n;
    }

private:
    sanja::ByteSource& body_;
    std::unique_lock<std::mutex>& coreLock_;
};

QueueHandle_t events;
PortExpander portExpander;
LedRing ledRing;
CardReader cardReader;
SdCard sdCard;
AudioPlayer audioPlayer;
Buttons buttons;
AudioOut audioOut{audioPlayer, portExpander};
HeadphoneJack headphoneJack{portExpander};
Encoder encoder;
SystemClock systemClock;
NvsStorage storage;
EspCrypto crypto;
Wifi wifi;
WebServer webServer;
std::mutex coreMutex;

void postEvent(const sanja::Event& event) {
    if (xQueueSend(events, &event, 0) != pdTRUE) {
        ESP_LOGW(kTag, "event queue full, dropping event");
    }
}

}  // namespace

extern "C" void app_main(void) {
    events = xQueueCreate(kEventQueueLength, sizeof(sanja::Event));

    // Peripheral power is active low on the ESPuino Complete; the RC522, the
    // LED ring and the SD card need it. Keep the speaker amp off until the
    // Box Core switches it on.
    ESP_ERROR_CHECK(portExpander.init());
    ESP_ERROR_CHECK(portExpander.setOutput(board::kChannelSpeakerAmpEnable, false));
    ESP_ERROR_CHECK(portExpander.setOutput(board::kChannelPeripheralPower, false));
    vTaskDelay(pdMS_TO_TICKS(50));  // let the peripherals settle

    ESP_ERROR_CHECK(ledRing.init());
    // Without NVS the box still plays; Positions and settings are then not kept.
    if (storage.init() != ESP_OK) ESP_LOGE(kTag, "NVS storage did not start");
    ESP_ERROR_CHECK(wifi.init(postEvent));

    // Without an SD card the box still runs; SD Folders then play nothing.
    sdCard.mount();
    if (audioPlayer.start(postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "audio player did not start");
    }

    static sanja::BoxCore core({ledRing, systemClock, sdCard, audioPlayer, audioOut, storage, wifi, crypto},
                               seedCards());
    static sanja::HttpApi api(core);
    {
        std::lock_guard<std::mutex> lock(coreMutex);
        // Headphones plugged in at boot are reported before Booted, so the
        // speaker never comes on.
        if (headphoneJack.init() != ESP_OK) {
            ESP_LOGE(kTag, "cannot read headphone detection");
        }
        if (headphoneJack.plugged()) core.handle(sanja::HeadphonesPlugged{});
        core.handle(sanja::Booted{});
    }

    const esp_err_t webErr = webServer.start([](const sanja::HttpRequest& request) {
        std::unique_lock<std::mutex> lock(coreMutex);
        if (request.bodySource == nullptr) return api.handle(request);
        CoreFreeWhileReceiving body(*request.bodySource, lock);
        sanja::HttpRequest unlocked = request;
        unlocked.bodySource = &body;
        return api.handle(unlocked);
    });
    if (webErr != ESP_OK) {
        ESP_LOGE(kTag, "web server did not start: %s", esp_err_to_name(webErr));
    }

    if (cardReader.start(postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "RC522 card reader did not start");
    }
    if (buttons.start(portExpander, postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "buttons did not start");
    }
    if (headphoneJack.start(postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "headphone detection did not start");
    }
    if (encoder.start(postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "encoder did not start");
    }

    // The image booted far enough to run the core: keep it (OTA rollback).
    esp_ota_mark_app_valid_cancel_rollback();

    sanja::Event event;
    for (;;) {
        const bool received = xQueueReceive(events, &event, kTickPeriod) == pdTRUE;
        {
            std::lock_guard<std::mutex> lock(coreMutex);
            if (received) core.handle(event);
            core.handle(sanja::TimeTick{});
        }
        ledRing.render(systemClock.nowMs());
    }
}
