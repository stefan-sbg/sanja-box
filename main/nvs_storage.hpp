#pragma once

#include <esp_err.h>
#include <nvs.h>

#include "box_core/ports.hpp"

// Storage port on NVS (internal flash). Each list is one JSON string under
// its own key in the "sanja" namespace, so it survives firmware updates.
class NvsStorage : public sanja::Storage {
public:
    // Initialises the NVS partition (erasing it only if its layout is from an
    // incompatible IDF version) and opens the namespace.
    esp_err_t init();

    std::vector<sanja::ParentAccount> loadParentAccounts() override;
    void saveParentAccounts(const std::vector<sanja::ParentAccount>& accounts) override;
    std::vector<sanja::Session> loadSessions() override;
    void saveSessions(const std::vector<sanja::Session>& sessions) override;
    std::vector<sanja::WifiNetwork> loadWifiNetworks() override;
    void saveWifiNetworks(const std::vector<sanja::WifiNetwork>& networks) override;

private:
    std::string load(const char* key);
    void save(const char* key, const std::string& json);

    nvs_handle_t handle_ = 0;
};
