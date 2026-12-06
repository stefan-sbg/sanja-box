#include "nvs_storage.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include <esp_check.h>
#include <esp_log.h>
#include <nvs_flash.h>

namespace {

constexpr const char* kTag = "nvs_storage";
constexpr const char* kPositionsNamespace = "positions";
constexpr std::uint8_t kPositionVersion = 1;

// One Position as stored. The full UID is kept so that a hashed key (UIDs
// longer than 7 bytes) can never return another Card's Position.
struct StoredPosition {
    std::uint8_t version;
    std::uint8_t uidLength;
    std::uint8_t uid[sanja::CardUid::kMaxLength];
    std::uint32_t trackIndex;
    std::uint32_t offsetMs;
};

// NVS keys are at most 15 characters: the UID in hex for 4- and 7-byte UIDs
// ("04a1b2c3d4e580"), "h" and an FNV-1a hash of the UID for 10-byte UIDs.
struct Key {
    char text[NVS_KEY_NAME_MAX_SIZE];
};

Key keyOf(const sanja::CardUid& card) {
    Key key{};
    if (card.length() * 2 < sizeof(key.text)) {
        for (std::size_t i = 0; i < card.length(); ++i) {
            std::snprintf(key.text + 2 * i, 3, "%02x", card.data()[i]);
        }
    } else {
        std::uint32_t hash = 2166136261u;
        for (std::size_t i = 0; i < card.length(); ++i) {
            hash = (hash ^ card.data()[i]) * 16777619u;
        }
        std::snprintf(key.text, sizeof(key.text), "h%08lx", static_cast<unsigned long>(hash));
    }
    return key;
}

}  // namespace

esp_err_t NvsStorage::init() {
    esp_err_t err = nvs_flash_init();  // ESP_OK if already initialised
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kTag, "NVS unusable (%s), erasing it", esp_err_to_name(err));
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), kTag, "erase");
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, kTag, "init");
    ESP_RETURN_ON_ERROR(nvs_open(kPositionsNamespace, NVS_READWRITE, &positions_), kTag, "open");
    open_ = true;
    return ESP_OK;
}

std::optional<sanja::Position> NvsStorage::loadPosition(const sanja::CardUid& card) {
    if (!open_) return std::nullopt;
    StoredPosition stored{};
    std::size_t length = sizeof(stored);
    if (nvs_get_blob(positions_, keyOf(card).text, &stored, &length) != ESP_OK) return std::nullopt;
    if (length != sizeof(stored) || stored.version != kPositionVersion || stored.uidLength != card.length() ||
        std::memcmp(stored.uid, card.data(), card.length()) != 0) {
        return std::nullopt;
    }
    return sanja::Position{stored.trackIndex, stored.offsetMs};
}

void NvsStorage::savePosition(const sanja::CardUid& card, const sanja::Position& position) {
    if (!open_) return;
    StoredPosition stored{};
    stored.version = kPositionVersion;
    stored.uidLength = static_cast<std::uint8_t>(card.length());
    std::memcpy(stored.uid, card.data(), card.length());
    stored.trackIndex = position.trackIndex;
    stored.offsetMs = position.offsetMs;
    esp_err_t err = nvs_set_blob(positions_, keyOf(card).text, &stored, sizeof(stored));
    if (err == ESP_OK) err = nvs_commit(positions_);
    if (err != ESP_OK) ESP_LOGE(kTag, "cannot save Position: %s", esp_err_to_name(err));
}

void NvsStorage::erasePosition(const sanja::CardUid& card) {
    if (!open_) return;
    esp_err_t err = nvs_erase_key(positions_, keyOf(card).text);
    if (err == ESP_ERR_NVS_NOT_FOUND) return;
    if (err == ESP_OK) err = nvs_commit(positions_);
    if (err != ESP_OK) ESP_LOGE(kTag, "cannot erase Position: %s", esp_err_to_name(err));
}
