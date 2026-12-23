#pragma once

#include <mutex>
#include <string>
#include <vector>

#include <esp_err.h>
#include <esp_event.h>
#include <esp_timer.h>

#include "box_core/events.hpp"
#include "box_core/ports.hpp"
#include "captive_dns.hpp"

// Wi-Fi adapter (NetworkPort). Joins the strongest saved network in range,
// keeps retrying in the background, runs the open setup access point with a
// captive-portal DNS, and announces the box as sanja-box.local via mDNS.
// Reports back through NetworkConnected / NetworkConnectFailed /
// NetworkDisconnected events.
class Wifi : public sanja::NetworkPort {
public:
    using EventSink = void (*)(const sanja::Event& event);

    static constexpr const char* kAccessPointSsid = "Sanja-Box";
    static constexpr const char* kHostname = "sanja-box";

    esp_err_t init(EventSink sink);

    void openSetupAccessPoint() override;
    void closeSetupAccessPoint() override;
    void join(const std::vector<sanja::WifiNetwork>& networks) override;

    // Power saving (on by default) lets the access point hold packets back
    // until the box listens again, 100 ms or more: too long for a stream.
    void setPowerSaving(bool on);
    // The signal of the joined network in dBm; 0 without one.
    int signalDbm() const;

private:
    static void onEvent(void* arg, esp_event_base_t base, int32_t id, void* data);
    static void onRetryTimer(void* arg);
    void scan();
    void connectToStrongestKnown();
    void retryLater();

    EventSink sink_ = nullptr;
    esp_timer_handle_t retryTimer_ = nullptr;
    CaptiveDns captiveDns_;
    std::mutex mutex_;  // guards the fields below; the event loop and the core task both use them
    std::vector<sanja::WifiNetwork> networks_;
    bool connected_ = false;
    std::string joinedSsid_;  // the network joined or being joined; empty if none
};
