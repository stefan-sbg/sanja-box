#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

#include "box_core/ports.hpp"
#include "bridge_link/box_link.hpp"
#include "bridge_link/link_keeper.hpp"
#include "bridge_sound.hpp"

// The BridgePort: the box's link to the Spotify Bridge (docs/adr/0005,
// docs/bridge-link.md). A task finds the bridge over mDNS and keeps one TCP
// connection to it. What is said on it and when to try again is decided in
// components/bridge_link; here are only mDNS, the socket and the task. The
// sound goes to the BridgeSound, whose frames go to the bridge.
class BridgeClient : public sanja::BridgePort {
public:
    explicit BridgeClient(BridgeSound& sound) : sound_(sound) {}

    // onOpened: the link to the bridge is open (again); called on the task.
    esp_err_t start(std::function<void()> onOpened = {});
    // The BridgeSound has something to send. From any task; returns at once.
    void wake();

    void connect(const std::string& code) override;
    void disconnect() override;
    sanja::BridgeConnection status() const override;
    std::optional<int> soloistDaysLeft() const override;

private:
    static void taskEntry(void* arg);
    void run();
    static std::vector<sockaddr_in> findBridges();
    // Connects to one bridge and stays there until the connection ends or
    // the pairing changes. generation: the pairing this is for.
    sanja::LinkEnd talkTo(const sockaddr_in& address, const std::string& code, std::uint32_t generation,
                          std::uint32_t& retryAfterMs);
    void setCode(const std::string& code);
    bool isCurrent(std::uint32_t generation) const;

    BridgeSound& sound_;
    std::function<void()> onOpened_;
    TaskHandle_t task_ = nullptr;
    std::atomic<int> wakeFd_{-1};  // an eventfd: ends the wait for the bridge
    mutable std::mutex mutex_;  // guards the members below; held only briefly
    std::string code_;          // empty while not paired
    std::uint32_t generation_ = 0;  // counts connect() and disconnect()
    sanja::LinkKeeper keeper_;
};
