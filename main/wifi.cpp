#include "wifi.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

#include <esp_log.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <mdns.h>

namespace {

constexpr const char* kTag = "wifi";
constexpr std::uint64_t kRetryAfterUs = 30ULL * 1000 * 1000;
constexpr std::uint16_t kMaxScanResults = 20;

}  // namespace

esp_err_t Wifi::init(EventSink sink) {
    sink_ = sink;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t* station = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(station, kHostname);

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    // The Box Core keeps the saved networks; the driver must not remember any.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &Wifi::onEvent, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &Wifi::onEvent, this));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    const esp_timer_create_args_t timerArgs = {
        .callback = &Wifi::onRetryTimer,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "wifi_retry",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&timerArgs, &retryTimer_));

    ESP_ERROR_CHECK(mdns_init());
    mdns_hostname_set(kHostname);
    mdns_instance_name_set("Sanja Box");
    mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
    return ESP_OK;
}

void Wifi::openSetupAccessPoint() {
    wifi_config_t config = {};
    std::strncpy(reinterpret_cast<char*>(config.ap.ssid), kAccessPointSsid, sizeof(config.ap.ssid));
    config.ap.ssid_len = std::strlen(kAccessPointSsid);
    config.ap.channel = 1;
    config.ap.authmode = WIFI_AUTH_OPEN;  // open by design; the API needs a session once Parent Accounts exist
    config.ap.max_connection = 4;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    captiveDns_.start();
    ESP_LOGI(kTag, "setup access point \"%s\" open", kAccessPointSsid);
}

void Wifi::closeSetupAccessPoint() {
    captiveDns_.stop();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_LOGI(kTag, "setup access point closed");
}

void Wifi::join(const std::vector<sanja::WifiNetwork>& networks) {
    bool connected;
    bool leave;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        networks_ = networks;
        connected = connected_;
        leave = !joinedSsid_.empty() &&
                std::none_of(networks_.begin(), networks_.end(),
                             [&](const sanja::WifiNetwork& n) { return n.ssid == joinedSsid_; });
        if (leave) joinedSsid_.clear();
    }
    if (leave) {
        // The network was deleted: leave it. The disconnect event reports
        // back and looks for the strongest remaining network.
        ESP_LOGI(kTag, "leaving a deleted network");
        esp_wifi_disconnect();
    } else if (!connected) {
        // Staying on a joined network is fine; the new list applies on the
        // next reconnect. Otherwise look for a network right away.
        scan();
    }
}

void Wifi::setPowerSaving(bool on) {
    const esp_err_t err = esp_wifi_set_ps(on ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
    if (err != ESP_OK) ESP_LOGW(kTag, "cannot switch power saving: %s", esp_err_to_name(err));
}

int Wifi::signalDbm() const {
    int dbm = 0;
    return esp_wifi_sta_get_rssi(&dbm) == ESP_OK ? dbm : 0;
}

void Wifi::scan() {
    esp_timer_stop(retryTimer_);
    const esp_err_t err = esp_wifi_scan_start(nullptr, false);
    if (err != ESP_OK) {
        // Busy connecting or scanning: that attempt reports back and retries.
        ESP_LOGD(kTag, "scan not started: %s", esp_err_to_name(err));
    }
}

void Wifi::retryLater() {
    esp_timer_stop(retryTimer_);
    esp_timer_start_once(retryTimer_, kRetryAfterUs);
}

void Wifi::onRetryTimer(void* arg) { static_cast<Wifi*>(arg)->scan(); }

void Wifi::connectToStrongestKnown() {
    // On the heap: this runs in the system event task, whose small stack
    // cannot hold the scan results.
    std::uint16_t count = kMaxScanResults;
    std::vector<wifi_ap_record_t> records(kMaxScanResults);
    if (esp_wifi_scan_get_ap_records(&count, records.data()) != ESP_OK) count = 0;

    std::lock_guard<std::mutex> lock(mutex_);
    const sanja::WifiNetwork* best = nullptr;
    int bestRssi = -1000;
    for (std::uint16_t i = 0; i < count; ++i) {
        const char* ssid = reinterpret_cast<const char*>(records[i].ssid);
        for (const auto& network : networks_) {
            if (network.ssid == ssid && records[i].rssi > bestRssi) {
                best = &network;
                bestRssi = records[i].rssi;
            }
        }
    }
    if (best == nullptr) {
        if (!networks_.empty()) {
            ESP_LOGI(kTag, "no saved network in range");
            sink_(sanja::NetworkConnectFailed{});
            retryLater();
        }
        return;
    }

    auto configBuffer = std::make_unique<wifi_config_t>();
    wifi_config_t& config = *configBuffer;
    std::strncpy(reinterpret_cast<char*>(config.sta.ssid), best->ssid.c_str(), sizeof(config.sta.ssid));
    std::strncpy(reinterpret_cast<char*>(config.sta.password), best->password.c_str(), sizeof(config.sta.password));
    config.sta.threshold.authmode = best->password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    ESP_LOGI(kTag, "joining \"%s\" (%d dBm)", best->ssid.c_str(), bestRssi);
    joinedSsid_ = best->ssid;
    esp_wifi_set_config(WIFI_IF_STA, &config);
    esp_wifi_connect();
}

void Wifi::onEvent(void* arg, esp_event_base_t base, int32_t id, void* data) {
    auto* self = static_cast<Wifi*>(arg);
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        self->connectToStrongestKnown();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const auto* event = static_cast<const wifi_event_sta_disconnected_t*>(data);
        bool wasConnected;
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            wasConnected = self->connected_;
            self->connected_ = false;
        }
        ESP_LOGI(kTag, "disconnected (reason %d)", event->reason);
        self->sink_(wasConnected ? sanja::Event{sanja::NetworkDisconnected{}}
                                 : sanja::Event{sanja::NetworkConnectFailed{}});
        if (wasConnected) {
            self->scan();
        } else {
            self->retryLater();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->connected_ = true;
        }
        ESP_LOGI(kTag, "connected, IP " IPSTR ", http://%s.local/", IP2STR(&event->ip_info.ip), kHostname);
        self->sink_(sanja::NetworkConnected{});
    }
}
