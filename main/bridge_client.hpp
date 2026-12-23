#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

#include "box_core/ports.hpp"
#include "bridge_link/box_link.hpp"
#include "bridge_link/link_keeper.hpp"

// The BridgePort: the box's link to the Spotify Bridge (docs/adr/0005,
// docs/bridge-link.md). A task finds the bridge over mDNS and keeps one TCP
// connection to it. What is said on it and when to try again is decided in
// components/bridge_link; here are only mDNS, the socket and the task.
class BridgeClient : public sanja::BridgePort {
public:
    esp_err_t start();

    void connect(const std::string& code) override;
    void disconnect() override;
    sanja::BridgeConnection status() const override;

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

    TaskHandle_t task_ = nullptr;
    mutable std::mutex mutex_;  // guards the members below; held only briefly
    std::string code_;          // empty while not paired
    std::uint32_t generation_ = 0;  // counts connect() and disconnect()
    sanja::LinkKeeper keeper_;
};
