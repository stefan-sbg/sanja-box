#pragma once

#include <optional>
#include <string>

#include "box_core/configuration.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// The pairing with the Spotify Bridge: the Pairing Code a Parent entered,
// kept in Storage, and the connection made with it.
class BridgePairing {
public:
    // bridge: null on a box built without it, which is never paired.
    BridgePairing(Storage& storage, BridgePort* bridge);

    // Connects if the box is paired; at boot.
    void start();
    // Nothing while the box is not paired.
    std::optional<BridgeConnection> connection() const;
    std::optional<int> soloistDaysLeft() const;
    // False if the code is malformed; an earlier pairing then stays.
    bool pair(const std::string& typedCode);
    void unpair();

private:
    Storage& storage_;
    BridgePort* bridge_;
    std::string code_;  // empty while not paired
};

}  // namespace sanja
