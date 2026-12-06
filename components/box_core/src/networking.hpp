#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "box_core/configuration.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// Networking: the saved Wi-Fi networks and the setup access point.
// With no network saved, the box opens the setup access point so a Parent
// can enter one. With networks saved, it only tries to join them; it never
// opens the access point by itself then, so SD playback is undisturbed when
// no known network is in range.
class Networking {
public:
    Networking(Storage& storage, NetworkPort& network);

    void start();
    AddNetworkOutcome add(const std::string& ssid, const std::string& password);
    DeleteNetworkOutcome remove(const std::string& ssid);
    std::vector<std::string> ssids() const;
    NetworkStatus status() const { return {state_, accessPointOpen_}; }

    void connected(std::uint32_t nowMs);
    void connectFailed();
    void disconnected();
    void tick(std::uint32_t nowMs);
    // Opens the setup access point for a while (Prev + Next held), also
    // when networks are saved, so a Parent can add one on the road.
    void openAccessPointOnDemand(std::uint32_t nowMs);

private:
    void join();
    void openAccessPoint();
    void closeAccessPoint();

    Storage& storage_;
    NetworkPort& network_;
    std::vector<WifiNetwork> networks_;
    NetworkState state_ = NetworkState::NotConfigured;
    bool accessPointOpen_ = false;
    // Closing after setup: the grace period once the box joined a network.
    std::optional<std::uint32_t> closeAccessPointAtMs_;
    // Closing an access point opened on demand, whatever the connection does.
    std::optional<std::uint32_t> onDemandClosesAtMs_;
};

}  // namespace sanja
