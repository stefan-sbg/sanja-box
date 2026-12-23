// Firmware entry point: wires the hardware adapters to the Box Core.
// Adapters post events into one queue; this task feeds them to the core,
// together with a TimeTick every few milliseconds. The web server calls the
// core from its own task, so every call into the core holds coreMutex.

#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include <esp_log.h>
#include <sdkconfig.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "board.hpp"
#include "audio_output.hpp"
#include "audio_player.hpp"
#include "battery_gauge.hpp"
#include "box_core/box_core.hpp"
#include "box_core/firmware_update.hpp"
#include "buttons.hpp"
#include "card_reader.hpp"
#include "encoder.hpp"
#include "headphone_jack.hpp"
#include "crypto.hpp"
#include "http_api/http_api.hpp"
#include "led_ring.hpp"
#include "nvs_storage.hpp"
#include "ota.hpp"
#include "port_expander.hpp"
#include "power_switch.hpp"
#include "sd_card.hpp"
#include "web_server.hpp"
#include "wifi.hpp"

#ifdef CONFIG_SANJA_SPOTIFY
#include "spotify_accounts.hpp"
#include "spotify_web_api.hpp"
#ifdef CONFIG_SANJA_SPOTIFY_BRIDGE
#include "bridge_client.hpp"
#include "bridge_receiver.hpp"
#include "bridge_sound.hpp"
#else
#include "cspot_receiver.hpp"
#endif
#endif

namespace {

constexpr const char* kTag = "sanja_box";
constexpr TickType_t kTickPeriod = pdMS_TO_TICKS(20);
constexpr UBaseType_t kEventQueueLength = 16;

static_assert(std::is_trivially_copyable_v<sanja::Event>, "events are copied through a FreeRTOS queue");

class SystemClock : public sanja::Clock {
public:
    std::uint32_t nowMs() const override { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }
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
#ifdef CONFIG_SANJA_SPOTIFY
EspSpotifyAccounts spotifyAccounts;
#endif
Wifi wifi;
#ifdef CONFIG_SANJA_SPOTIFY
#ifdef CONFIG_SANJA_SPOTIFY_BRIDGE
BridgeSound bridgeSound{audioPlayer, wifi};
BridgeClient bridgeClient{bridgeSound};
BridgeReceiver spotifyReceiver{bridgeClient, bridgeSound};
#else
CspotReceiver spotifyReceiver{audioPlayer};
#endif
EspSpotifyWebApi spotifyWebApi{spotifyReceiver};
#endif
WebServer webServer;
std::mutex coreMutex;
BatteryGauge batteryGauge;
sanja::BoxCore* runningCore = nullptr;
// Before restarting into a new firmware, pause and keep the Position, as
// when the Card is taken off; the reader finds the Card again after the
// restart and playback continues there.
OtaSlot otaSlot([] {
    if (runningCore == nullptr) return;
    std::lock_guard<std::mutex> lock(coreMutex);
    runningCore->handle(sanja::CardRemoved{});
});
OtaRunningImage runningImage;
// After a firmware update: the new image stays only if it can keep its
// data and serve the Web App (so a Parent can update again), and then
// runs stably for a while; otherwise the box returns to the old image.
sanja::BootConfirmation bootConfirmation{runningImage};
// Waking from deep sleep boots afresh: an image that passed its self-check
// is kept before the box sleeps, or the bootloader would roll it back.
PowerSwitch powerSwitch{portExpander, ledRing, [] { bootConfirmation.poweringOff(); }};

void postEvent(const sanja::Event& event) {
    if (xQueueSend(events, &event, 0) != pdTRUE) {
        ESP_LOGW(kTag, "event queue full, dropping event");
    }
}

#ifdef CONFIG_SANJA_SPOTIFY_BRIDGE
#ifdef CONFIG_SANJA_BRIDGE_TEST_TONE
constexpr bool kTestTone = true;
#else
constexpr bool kTestTone = false;
#endif

void playTestTone() { bridgeSound.play(R"({"type":"tone"})"); }

void startBridge() {
    ESP_LOGI(kTag, "built for the Spotify Bridge");
    const auto heard = [](const sanja::SoundMarker& marker) {
        if (!kTestTone) {
            spotifyReceiver.heard(marker, postEvent);
        } else if (marker.end) {
            playTestTone();  // again
        }
    };
    const auto away = [] { spotifyReceiver.soundStaysAway(postEvent); };
    if (bridgeSound.start(heard, away, [] { bridgeClient.wake(); }) != ESP_OK) {
        ESP_LOGE(kTag, "the sound of the Spotify Bridge did not start");
    }
    const auto opened = [] {
        if (kTestTone) playTestTone();
    };
    if (bridgeClient.start(opened) != ESP_OK) ESP_LOGE(kTag, "the link to the Spotify Bridge did not start");
}

// In the test mode there is no Card that Play/Pause could belong to.
void testModeEvent(const sanja::Event& event) {
    const auto* pressed = std::get_if<sanja::ButtonPressed>(&event);
    if (!kTestTone || pressed == nullptr || pressed->button != sanja::Button::PlayPause) return;
    bridgeSound.isPaused() ? bridgeSound.resume() : bridgeSound.pause();
}
#endif

}  // namespace

extern "C" void app_main(void) {
    events = xQueueCreate(kEventQueueLength, sizeof(sanja::Event));

    // Peripheral power is active low on the ESPuino Complete; the RC522, the
    // LED ring and the SD card need it. Keep the speaker amp off until the
    // Box Core switches it on.
    ESP_ERROR_CHECK(portExpander.init());
    // Woken from deep sleep by anything but the encoder button: sleep again
    // before powering anything.
    PowerSwitch::sleepAgainUnlessEncoderWoke(portExpander);
    ESP_ERROR_CHECK(portExpander.setOutput(board::kChannelSpeakerAmpEnable, false));
    ESP_ERROR_CHECK(portExpander.setOutput(board::kChannelPeripheralPower, false));
    vTaskDelay(pdMS_TO_TICKS(50));  // let the peripherals settle

    ESP_ERROR_CHECK(ledRing.init());
    // Without NVS the box still plays; Positions and settings are then not kept.
    const bool storageOk = storage.init() == ESP_OK;
    if (!storageOk) ESP_LOGE(kTag, "NVS storage did not start");
    ESP_ERROR_CHECK(wifi.init(postEvent));

    // Without an SD card the box still runs; SD Folders then play nothing.
    sdCard.mount();
    if (audioPlayer.start(postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "audio player did not start");
    }

    sanja::Settings settings;
    sanja::BoxCore::Ports ports{ledRing, systemClock, sdCard, audioPlayer, audioOut, storage, wifi, crypto, &powerSwitch};
#ifdef CONFIG_SANJA_SPOTIFY
    settings.spotify.redirectUri = CONFIG_SANJA_SPOTIFY_REDIRECT_URI;
    // Spotify token requests block the web server task for up to a few
    // seconds while it holds coreMutex (only when connecting or refreshing).
    ports.spotify.emplace(sanja::SpotifyPorts{spotifyAccounts, spotifyReceiver, spotifyWebApi});
#ifdef CONFIG_SANJA_SPOTIFY_BRIDGE
    ports.bridge = &bridgeClient;
#endif
#else
    ESP_LOGI(kTag, "built without Spotify: SD Folders only");
#endif
    static sanja::BoxCore core(ports, {}, settings);
    runningCore = &core;
    static sanja::FirmwareUpdate firmwareUpdate(otaSlot, runningFirmwareVersion());
    static sanja::HttpApi api(core, &firmwareUpdate);
    {
        std::lock_guard<std::mutex> lock(coreMutex);
        // Headphones plugged in at boot are reported before Booted, so the
        // speaker never comes on.
        if (headphoneJack.init() != ESP_OK) {
            ESP_LOGE(kTag, "cannot read headphone detection");
        }
        if (headphoneJack.plugged()) core.handle(sanja::HeadphonesPlugged{});
        // A first battery measurement before Booted, so a tap on the encoder
        // can show the level at once (and a critical cell powers off at once).
        std::uint16_t batteryMv = 0;
        if (batteryGauge.init() != ESP_OK) {
            ESP_LOGE(kTag, "cannot measure the battery");
        } else if (batteryGauge.measure(batteryMv)) {
            core.handle(sanja::BatteryMeasured{batteryMv});
        }
        core.handle(sanja::Booted{});
    }

    std::vector<httpd_uri_t> extraHandlers;  // beyond the HTTP API and the Web App
#ifdef CONFIG_SANJA_SPOTIFY
#ifdef CONFIG_SANJA_SPOTIFY_BRIDGE
    std::optional<sanja::KeepAwake> testKeepsAwake;  // app_main never returns
    if (kTestTone) {
        ESP_LOGW(kTag, "test mode: playing the bridge's test tone, no auto-off");
        std::lock_guard<std::mutex> lock(coreMutex);
        testKeepsAwake.emplace(core.keepAwake());
    }
    startBridge();
#else
    // The Spotify Connect receiver on the box itself.
    {
        std::lock_guard<std::mutex> lock(coreMutex);
        // The Parent's developer app; its Client Secret is set locally in
        // menuconfig (docs/adr/0003).
        spotifyReceiver.setAppCredentials(core.spotifyStatus().clientId, CONFIG_SANJA_SPOTIFY_RECEIVER_CLIENT_SECRET);
    }
    if (spotifyReceiver.start(
            postEvent, [] { return storage.loadSpotifyReceiverCredentials(); },
            [](const std::string& json) { storage.saveSpotifyReceiverCredentials(json); }) != ESP_OK) {
        ESP_LOGE(kTag, "Spotify Connect receiver did not start");
    }
    extraHandlers = spotifyReceiver.zeroconfHandlers();
#endif
    // The Web API that starts Contexts on the receiver. Its task takes
    // access tokens from the core without holding it while Spotify's
    // accounts service answers.
    const esp_err_t apiErr = spotifyWebApi.start(postEvent, []() -> std::optional<std::string> {
        sanja::SpotifyToken token;
        {
            std::lock_guard<std::mutex> lock(coreMutex);
            token = core.spotifyToken();
        }
        if (!token.refresh) return token.accessToken;
        const sanja::SpotifyTokenGrant grant =
            spotifyAccounts.refresh(token.refresh->clientId, token.refresh->refreshToken);
        std::lock_guard<std::mutex> lock(coreMutex);
        core.spotifyRefreshAnswered(*token.refresh, grant);
        return core.spotifyToken().accessToken;
    });
    if (apiErr != ESP_OK) ESP_LOGE(kTag, "Spotify Web API task did not start");
#endif

    const esp_err_t webErr = webServer.start(
        [](const sanja::HttpRequest& request) {
            std::lock_guard<std::mutex> lock(coreMutex);
            return api.handle(request);
        },
        extraHandlers);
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
    if (batteryGauge.start(postEvent) != ESP_OK) {
        ESP_LOGE(kTag, "battery measurement did not start");
    }

#ifdef CONFIG_SANJA_ROLLBACK_TEST
    const bool rollbackTest = true;
#else
    const bool rollbackTest = false;
#endif
    if (rollbackTest) ESP_LOGW(kTag, "rollback test image: failing the self-check");
    bootConfirmation.selfCheck(storageOk && webErr == ESP_OK && !rollbackTest, systemClock.nowMs());

    sanja::Event event;
    for (;;) {
        const bool received = xQueueReceive(events, &event, kTickPeriod) == pdTRUE;
        {
            std::lock_guard<std::mutex> lock(coreMutex);
            if (received) core.handle(event);
            core.handle(sanja::TimeTick{});
        }
#ifdef CONFIG_SANJA_SPOTIFY_BRIDGE
        if (received) testModeEvent(event);
#endif
        ledRing.render(systemClock.nowMs());
        bootConfirmation.tick(systemClock.nowMs());
    }
}
