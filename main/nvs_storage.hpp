#pragma once

#include <string>

#include <esp_err.h>
#include <nvs.h>

#include "box_core/ports.hpp"

// The Storage port in the NVS partition of the internal flash. NVS writes
// are atomic per key and wear-levelled, and the partition is not touched by
// firmware updates.
// - Each Card's Position is one blob in the "positions" namespace, keyed by
//   the Card's UID.
// - The configuration (Parent Accounts, sessions, Wi-Fi networks) is one JSON
//   string per list in the "sanja" namespace; the Spotify connection (Client
//   ID, refresh token) is a one-element list there too, and the Settings are
//   one JSON object there. The Spotify Bridge's Pairing Code is a plain
//   string there.
// - The Cards are one JSON blob ("cards" in the "sanja" namespace); a blob,
//   because a string holds at most 4000 bytes and 100 Cards need more.
class NvsStorage : public sanja::Storage {
public:
    // Initialises NVS (erasing it if its format is unusable) and opens the
    // namespaces. Without it, nothing is loaded or saved.
    esp_err_t init();

    std::optional<sanja::Position> loadPosition(const sanja::CardUid& card) override;
    void savePosition(const sanja::CardUid& card, const sanja::Position& position) override;
    void erasePosition(const sanja::CardUid& card) override;

    std::vector<sanja::Card> loadCards() override;
    void saveCards(const std::vector<sanja::Card>& cards) override;

    std::vector<sanja::ParentAccount> loadParentAccounts() override;
    void saveParentAccounts(const std::vector<sanja::ParentAccount>& accounts) override;
    std::vector<sanja::Session> loadSessions() override;
    void saveSessions(const std::vector<sanja::Session>& sessions) override;
    std::vector<sanja::WifiNetwork> loadWifiNetworks() override;
    void saveWifiNetworks(const std::vector<sanja::WifiNetwork>& networks) override;
    sanja::SpotifyConnection loadSpotifyConnection() override;
    void saveSpotifyConnection(const sanja::SpotifyConnection& connection) override;
    std::string loadBridgeCode() override;
    void saveBridgeCode(const std::string& code) override;

    std::optional<sanja::Settings> loadSettings() override;
    void saveSettings(const sanja::Settings& settings) override;

    // The Spotify Connect receiver's stored credentials (cspot's JSON) after
    // pairing; firmware only, the Box Core does not need them.
    std::string loadSpotifyReceiverCredentials();
    void saveSpotifyReceiverCredentials(const std::string& json);

private:
    std::string loadConfig(const char* key);
    void saveConfig(const char* key, const std::string& json);

    nvs_handle_t positions_ = 0;
    nvs_handle_t config_ = 0;
    bool open_ = false;
};
