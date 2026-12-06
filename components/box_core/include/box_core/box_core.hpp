#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/configuration.hpp"
#include "box_core/events.hpp"
#include "box_core/now_playing.hpp"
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
    };

    // knownCards seeds the Card Registry. The configuration (Parent
    // Accounts, sessions, Wi-Fi networks) is loaded from Storage.
    BoxCore(Ports ports, std::vector<Card> knownCards, Settings settings = {});
    ~BoxCore();
    BoxCore(const BoxCore&) = delete;
    BoxCore& operator=(const BoxCore&) = delete;

    void handle(const Event& event);

    // What the box is doing ("Jetzt" in the Web App).
    NowPlaying nowPlaying() const;

    // --- Configuration input (from the HTTP API) ---

    // Parent Accounts and sessions.
    // First run: no Parent Account exists yet.
    bool isFirstRun() const;
    // Creates the first Parent Account and logs it in; only during first run.
    SessionResult createFirstParent(const std::string& name, const std::string& password);
    SessionResult login(const std::string& name, const std::string& password);
    void logout(const std::string& token);
    // Adds another Parent Account with the same rights (at most two in all).
    AddParentOutcome addParent(const std::string& name, const std::string& password);
    // The names of the Parent Accounts, oldest first.
    std::vector<std::string> parentNames() const;
    // The name of the Parent the session belongs to, or nothing if the token
    // is not a valid session.
    std::optional<std::string> parentOfSession(const std::string& token) const;

    // Wi-Fi.
    AddNetworkOutcome addNetwork(const std::string& ssid, const std::string& password);
    std::vector<std::string> savedNetworks() const;
    NetworkStatus networkStatus() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sanja
