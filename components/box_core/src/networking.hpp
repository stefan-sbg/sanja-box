#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "box_core/configuration.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// Networking: the saved Wi-Fi networks and the setup access point.
// With no network saved (at boot, or once the last one is deleted), the box
// opens the setup access point so a Parent can enter one. With networks
// saved, it only tries to join them; it never opens the access point by
// itself then, so SD playback is undisturbed when no known network is in
// range. However it was opened, the access point closes after 10 minutes
// without a Parent using the Web App; Prev + Next open it again.
class Networking {
public:
    Networking(Storage& storage, NetworkPort& network);

    void start(std::uint32_t nowMs);
    AddNetworkOutcome add(const std::string& ssid, const std::string& password);
    DeleteNetworkOutcome remove(const std::string& ssid, std::uint32_t nowMs);
    std::vector<std::string> ssids() const;
    NetworkStatus status() const { return {state_, accessPointOpen_}; }

    void connected(std::uint32_t nowMs);
    void connectFailed();
    void disconnected();
    void tick(std::uint32_t nowMs);
    // Opens the setup access point for a while (Prev + Next held), also
    // when networks are saved, so a Parent can add one on the road.
    void openAccessPointOnDemand(std::uint32_t nowMs);
    // A Parent uses the Web App: an open access point stays open another
    // 10 minutes.
    void parentActive(std::uint32_t nowMs);

private:
    void join();
    void openAccessPoint(std::uint32_t nowMs);
    void closeAccessPoint();

    Storage& storage_;
    NetworkPort& network_;
    std::vector<WifiNetwork> networks_;
    NetworkState state_ = NetworkState::NotConfigured;
    bool accessPointOpen_ = false;
    // Closing after setup: the grace period once the box joined a network.
    std::optional<std::uint32_t> closeAccessPointAtMs_;
    // Closing an access point no Parent uses, whatever the connection does.
    std::optional<std::uint32_t> unusedClosesAtMs_;
    // Opened with Prev + Next: joining a network does not close it early.
    bool onDemand_ = false;
};

}  // namespace sanja
