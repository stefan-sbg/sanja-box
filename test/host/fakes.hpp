#pragma once

// Fake ports for driving the Box Core in host tests.

#include <cstdint>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja::fakes {

class FakeLed : public LedPort {
public:
    void show(LedPattern pattern) override { shown.push_back(pattern); }
    LedPattern current() const { return shown.empty() ? LedPattern::Off : shown.back(); }
    std::vector<LedPattern> shown;
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

// Keeps everything in memory; share one instance between two cores to
// simulate a reboot.
class FakeStorage : public Storage {
public:
    std::vector<ParentAccount> loadParentAccounts() override { return accounts; }
    void saveParentAccounts(const std::vector<ParentAccount>& a) override { accounts = a; }
    std::vector<Session> loadSessions() override { return sessions; }
    void saveSessions(const std::vector<Session>& s) override { sessions = s; }
    std::vector<WifiNetwork> loadWifiNetworks() override { return networks; }
    void saveWifiNetworks(const std::vector<WifiNetwork>& n) override { networks = n; }

    std::vector<ParentAccount> accounts;
    std::vector<Session> sessions;
    std::vector<WifiNetwork> networks;
};

class FakeNetwork : public NetworkPort {
public:
    void openSetupAccessPoint() override { accessPointOpen = true; }
    void closeSetupAccessPoint() override { accessPointOpen = false; }
    void join(const std::vector<WifiNetwork>& networks) override { joining.push_back(networks); }

    bool accessPointOpen = false;
    std::vector<std::vector<WifiNetwork>> joining;  // every join() call
};

// Deterministic stand-in: tokens count up, the "hash" is readable.
class FakeCrypto : public Crypto {
public:
    std::string randomToken() override { return "token" + std::to_string(++counter); }
    std::string hashPassword(const std::string& password, const std::string& salt) override {
        return "hash(" + salt + ":" + password + ")";
    }
    int counter = 0;
};

}  // namespace sanja::fakes
