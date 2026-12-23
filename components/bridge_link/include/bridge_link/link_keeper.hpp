#pragma once

#include <cstdint>
#include <optional>

#include "box_core/configuration.hpp"
#include "bridge_link/box_link.hpp"

namespace sanja {

// Keeps the box connected to its Spotify Bridge: decides when to try (again)
// and what to tell the Parent meanwhile.
class LinkKeeper {
public:
    // A Pairing Code to connect with: try at once.
    void start(std::uint32_t nowMs);
    // Is it time to look for the bridge?
    bool isDue(std::uint32_t nowMs) const;
    // Both sides have proved the code; loggedIn: what the bridge says about
    // Spotify; soloistDaysLeft: and about its build of Soloist, if known.
    void connected(bool loggedIn, std::optional<int> soloistDaysLeft = std::nullopt);
    // An attempt failed or the connection ended. retryAfterMs: with
    // LinkEnd::TooManyAttempts, how long the bridge wants the box to wait.
    void ended(LinkEnd end, std::uint32_t retryAfterMs, std::uint32_t nowMs);
    BridgeConnection status() const { return status_; }
    // Known only while connected.
    std::optional<int> soloistDaysLeft() const { return connected_ ? soloistDaysLeft_ : std::nullopt; }

private:
    BridgeConnection status_ = BridgeConnection::Connecting;
    std::optional<int> soloistDaysLeft_;
    bool connected_ = false;
    std::uint32_t dueMs_ = 0;
};

}  // namespace sanja
