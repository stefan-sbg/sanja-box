#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/configuration.hpp"
#include "box_core/events.hpp"
#include "box_core/ports.hpp"
#include "box_core/settings.hpp"

namespace sanja {

// The hardware-independent box: events go in through handle(), commands come
// out through the ports. All behaviour lives behind this facade.
class BoxCore {
public:
    struct Ports {
        LedPort& led;
        Clock& clock;
        SdFiles& sdFiles;
        Player& player;
        AudioOutput& audioOutput;
        Storage& storage;
        NetworkPort& network;
        Crypto& crypto;
        // Optional: without a Power port the box never switches itself off.
        Power* power = nullptr;
    };

    // knownCards seeds the Card Registry. The configuration (Parent
    // Accounts, sessions, Wi-Fi networks) is loaded from Storage, and so are
    // the Settings; settings are the defaults until a Parent saves others.
    BoxCore(Ports ports, std::vector<Card> knownCards, Settings settings = {});
    ~BoxCore();
    BoxCore(const BoxCore&) = delete;
    BoxCore& operator=(const BoxCore&) = delete;

    void handle(const Event& event);

    // --- Configuration input (from the HTTP API) ---

    // Parent Accounts and sessions.
    // First run: no Parent Account exists yet.
    bool isFirstRun() const;
    // Creates the first Parent Account and logs it in; only during first run.
    SessionResult createFirstParent(const std::string& name, const std::string& password);
    SessionResult login(const std::string& name, const std::string& password);
    void logout(const std::string& token);
    // The name of the Parent the session belongs to, or nothing if the token
    // is not a valid session.
    std::optional<std::string> parentOfSession(const std::string& token) const;

    // Wi-Fi.
    AddNetworkOutcome addNetwork(const std::string& ssid, const std::string& password);
    std::vector<std::string> savedNetworks() const;
    NetworkStatus networkStatus() const;

    // Settings ("Einstellungen").
    Settings settings() const;
    // Validates the Settings, saves them and applies them at once.
    UpdateSettingsOutcome updateSettings(const Settings& settings);
    // The battery's charge, 0..100 per cent; nothing before the first
    // measurement.
    std::optional<std::uint8_t> batteryPercent() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sanja
