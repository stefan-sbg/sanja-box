#include "networking.hpp"

#include <algorithm>

namespace sanja {

namespace {
// After the box joined a network during setup, the access point stays open
// this long so the phone on it can still learn the box's new address.
constexpr std::uint32_t kAccessPointGraceMs = 60'000;
// An access point closes after this long without a Parent using the Web App.
constexpr std::uint32_t kUnusedAccessPointMs = 10 * 60'000;
constexpr std::size_t kMaxNetworks = 3;
constexpr std::size_t kMaxSsidLength = 32;
// WPA2 passphrases have 8 to 63 characters; open networks have none.
constexpr std::size_t kMinPasswordLength = 8;
constexpr std::size_t kMaxPasswordLength = 63;

// Signed difference keeps working when the millisecond counter wraps.
bool reached(const std::optional<std::uint32_t>& atMs, std::uint32_t nowMs) {
    return atMs && static_cast<std::int32_t>(nowMs - *atMs) >= 0;
}

bool isValidNetwork(const std::string& ssid, const std::string& password) {
    const bool validPassword =
        password.empty() || (password.size() >= kMinPasswordLength && password.size() <= kMaxPasswordLength);
    return !ssid.empty() && ssid.size() <= kMaxSsidLength && validPassword;
}
}  // namespace

Networking::Networking(Storage& storage, NetworkPort& network)
    : storage_(storage), network_(network), networks_(storage.loadWifiNetworks()) {}

void Networking::start(std::uint32_t nowMs) {
    if (networks_.empty()) {
        openAccessPoint(nowMs);
    } else {
        join();
    }
}

AddNetworkOutcome Networking::add(const std::string& ssid, const std::string& password) {
    if (!isValidNetwork(ssid, password)) return AddNetworkOutcome::Invalid;
    const auto saved =
        std::find_if(networks_.begin(), networks_.end(), [&](const WifiNetwork& n) { return n.ssid == ssid; });
    if (saved != networks_.end()) {
        saved->password = password;
    } else if (networks_.size() >= kMaxNetworks) {
        return AddNetworkOutcome::Full;
    } else {
        networks_.push_back(WifiNetwork{ssid, password});
    }
    storage_.saveWifiNetworks(networks_);
    join();
    return AddNetworkOutcome::Ok;
}

DeleteNetworkOutcome Networking::remove(const std::string& ssid, std::uint32_t nowMs) {
    const auto saved =
        std::find_if(networks_.begin(), networks_.end(), [&](const WifiNetwork& n) { return n.ssid == ssid; });
    if (saved == networks_.end()) return DeleteNetworkOutcome::NotFound;
    networks_.erase(saved);
    storage_.saveWifiNetworks(networks_);
    // The adapter leaves the deleted network if it is on it and joins the
    // strongest remaining one; it reports that with NetworkDisconnected and
    // NetworkConnected, so the state stays until then.
    network_.join(networks_);
    if (networks_.empty()) {
        // As on a fresh box, also if it was opened on demand.
        state_ = NetworkState::NotConfigured;
        closeAccessPointAtMs_.reset();
        onDemand_ = false;
        openAccessPoint(nowMs);
    }
    return DeleteNetworkOutcome::Ok;
}

std::vector<std::string> Networking::ssids() const {
    std::vector<std::string> result;
    for (const auto& n : networks_) result.push_back(n.ssid);
    return result;
}

void Networking::connected(std::uint32_t nowMs) {
    state_ = NetworkState::Connected;
    if (accessPointOpen_ && !onDemand_) closeAccessPointAtMs_ = nowMs + kAccessPointGraceMs;
}

void Networking::connectFailed() {
    if (!networks_.empty()) state_ = NetworkState::Failed;
}

void Networking::disconnected() {
    if (!networks_.empty()) state_ = NetworkState::Connecting;
    closeAccessPointAtMs_.reset();
}

void Networking::tick(std::uint32_t nowMs) {
    if (reached(closeAccessPointAtMs_, nowMs) || reached(unusedClosesAtMs_, nowMs)) closeAccessPoint();
}

void Networking::openAccessPointOnDemand(std::uint32_t nowMs) {
    closeAccessPointAtMs_.reset();
    onDemand_ = true;
    openAccessPoint(nowMs);
}

void Networking::parentActive(std::uint32_t nowMs) {
    if (accessPointOpen_) unusedClosesAtMs_ = nowMs + kUnusedAccessPointMs;
}

void Networking::join() {
    state_ = NetworkState::Connecting;
    network_.join(networks_);
}

// Opens the access point, or keeps it open another 10 minutes.
void Networking::openAccessPoint(std::uint32_t nowMs) {
    unusedClosesAtMs_ = nowMs + kUnusedAccessPointMs;
    if (accessPointOpen_) return;
    accessPointOpen_ = true;
    network_.openSetupAccessPoint();
}

void Networking::closeAccessPoint() {
    closeAccessPointAtMs_.reset();
    unusedClosesAtMs_.reset();
    onDemand_ = false;
    accessPointOpen_ = false;
    network_.closeSetupAccessPoint();
}

}  // namespace sanja
