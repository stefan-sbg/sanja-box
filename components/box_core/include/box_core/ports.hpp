#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "box_core/configuration.hpp"

namespace sanja {

// Outputs of the Box Core. Hardware adapters implement these; host tests use
// fakes. Ports describe *what* the box shows or does, never *how*.

// What the LED ring should show. The LED adapter renders each pattern
// (including its animation) until it is told to show another one.
enum class LedPattern {
    Off,
    Boot,         // boot animation after power-on
    Idle,         // nothing to report
    KnownCard,    // short green flash: the box knows the placed Card
    UnknownCard,  // short red flash: the box does not know the placed Card
};

class LedPort {
public:
    virtual ~LedPort() = default;
    // Called only when the pattern changes.
    virtual void show(LedPattern pattern) = 0;
};

// Monotonic milliseconds since boot.
class Clock {
public:
    virtual ~Clock() = default;
    virtual std::uint32_t nowMs() const = 0;
};

// Persistent storage for the configuration (internal flash on the box).
class Storage {
public:
    virtual ~Storage() = default;
    virtual std::vector<ParentAccount> loadParentAccounts() = 0;
    virtual void saveParentAccounts(const std::vector<ParentAccount>& accounts) = 0;
    virtual std::vector<Session> loadSessions() = 0;
    virtual void saveSessions(const std::vector<Session>& sessions) = 0;
    virtual std::vector<WifiNetwork> loadWifiNetworks() = 0;
    virtual void saveWifiNetworks(const std::vector<WifiNetwork>& networks) = 0;
};

// Wi-Fi: the setup access point and joining saved networks. The adapter
// reports back with NetworkConnected / NetworkConnectFailed /
// NetworkDisconnected events.
class NetworkPort {
public:
    virtual ~NetworkPort() = default;
    virtual void openSetupAccessPoint() = 0;
    virtual void closeSetupAccessPoint() = 0;
    // Join the strongest of these networks that is in range, and keep
    // trying in the background while none is.
    virtual void join(const std::vector<WifiNetwork>& networks) = 0;
};

// Randomness and password hashing.
class Crypto {
public:
    virtual ~Crypto() = default;
    // A fresh, unguessable random string (hex), e.g. for session tokens.
    virtual std::string randomToken() = 0;
    // A slow, salted hash of the password.
    virtual std::string hashPassword(const std::string& password, const std::string& salt) = 0;
};

}  // namespace sanja
