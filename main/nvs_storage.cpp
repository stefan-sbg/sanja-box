#include "nvs_storage.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <utility>

#include <cJSON.h>
#include <esp_check.h>
#include <esp_log.h>
#include <nvs_flash.h>

namespace {

constexpr const char* kTag = "nvs_storage";

// --- Positions ---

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

// --- Configuration ---

constexpr const char* kConfigNamespace = "sanja";
constexpr const char* kKeyAccounts = "accounts";
constexpr const char* kKeySessions = "sessions";
constexpr const char* kKeyWifi = "wifi";
constexpr const char* kKeySettings = "settings";
constexpr const char* kKeySpotify = "spotify";
constexpr const char* kKeySpotifyReceiver = "spotify-rx";
constexpr const char* kKeyBridgeCode = "bridge-code";
constexpr const char* kKeyCards = "cards";

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

// The string fields of a record and their JSON keys.
template <typename T>
using Fields = std::initializer_list<std::pair<const char*, std::string T::*>>;

template <typename T>
std::string toJson(const std::vector<T>& items, Fields<T> fields) {
    Json array(cJSON_CreateArray());
    for (const T& item : items) {
        cJSON* object = cJSON_CreateObject();
        for (const auto& [key, member] : fields) cJSON_AddStringToObject(object, key, (item.*member).c_str());
        cJSON_AddItemToArray(array.get(), object);
    }
    char* text = cJSON_PrintUnformatted(array.get());
    std::string result = text != nullptr ? text : "[]";
    cJSON_free(text);
    return result;
}

template <typename T>
std::vector<T> fromJson(const std::string& text, Fields<T> fields) {
    std::vector<T> items;
    Json array(cJSON_Parse(text.c_str()));
    const cJSON* object = nullptr;
    cJSON_ArrayForEach(object, array.get()) {
        T item{};
        for (const auto& [key, member] : fields) {
            const cJSON* value = cJSON_GetObjectItemCaseSensitive(object, key);
            if (cJSON_IsString(value)) item.*member = value->valuestring;
        }
        items.push_back(std::move(item));
    }
    return items;
}

const Fields<sanja::ParentAccount> kAccountFields = {
    {"name", &sanja::ParentAccount::name},
    {"salt", &sanja::ParentAccount::salt},
    {"hash", &sanja::ParentAccount::passwordHash},
};
const Fields<sanja::Session> kSessionFields = {
    {"token", &sanja::Session::token},
    {"parent", &sanja::Session::parentName},
};
const Fields<sanja::SpotifyConnection> kSpotifyFields = {
    {"clientId", &sanja::SpotifyConnection::clientId},
    {"refresh", &sanja::SpotifyConnection::refreshToken},
};
const Fields<sanja::WifiNetwork> kWifiFields = {
    {"ssid", &sanja::WifiNetwork::ssid},
    {"password", &sanja::WifiNetwork::password},
};

// The Settings' number fields and their JSON keys.
struct SettingsField {
    const char* key;
    std::uint16_t (*get)(const sanja::Settings&);
    void (*set)(sanja::Settings&, std::uint16_t);
};

const SettingsField kSettingsFields[] = {
    {"startVolume", [](const sanja::Settings& s) -> std::uint16_t { return s.volume.startVolume; },
     [](sanja::Settings& s, std::uint16_t v) { s.volume.startVolume = static_cast<std::uint8_t>(v); }},
    {"speakerMaxVolume", [](const sanja::Settings& s) -> std::uint16_t { return s.volume.speakerMaxVolume; },
     [](sanja::Settings& s, std::uint16_t v) { s.volume.speakerMaxVolume = static_cast<std::uint8_t>(v); }},
    {"headphoneMaxVolume", [](const sanja::Settings& s) -> std::uint16_t { return s.volume.headphoneMaxVolume; },
     [](sanja::Settings& s, std::uint16_t v) { s.volume.headphoneMaxVolume = static_cast<std::uint8_t>(v); }},
    {"ledBrightness", [](const sanja::Settings& s) -> std::uint16_t { return s.led.brightnessPercent; },
     [](sanja::Settings& s, std::uint16_t v) { s.led.brightnessPercent = static_cast<std::uint8_t>(v); }},
    {"autoOffMinutes", [](const sanja::Settings& s) -> std::uint16_t { return s.power.autoOffMinutes; },
     [](sanja::Settings& s, std::uint16_t v) { s.power.autoOffMinutes = v; }},
    // 1 or 0; settings saved before it existed keep the default (pause).
    {"pauseOnCardRemoved", [](const sanja::Settings& s) -> std::uint16_t { return s.playback.pauseOnCardRemoved; },
     [](sanja::Settings& s, std::uint16_t v) { s.playback.pauseOnCardRemoved = v != 0; }},
};

// --- Cards ---
// [{"uid": "04a1b2c3d4e580", "name": "Bobo", "type": "sd-folder", "path": "/Bobo"}]
// A Spotify Context is {"type": "spotify", "uri": "spotify:album:...", "context": "<its name>"}.

std::string hexOf(const sanja::CardUid& uid) {
    std::string hex;
    char byte[3];
    for (std::size_t i = 0; i < uid.length(); ++i) {
        std::snprintf(byte, sizeof(byte), "%02x", uid.data()[i]);
        hex += byte;
    }
    return hex;
}

sanja::CardUid uidOf(const std::string& hex) {
    std::uint8_t bytes[sanja::CardUid::kMaxLength] = {};
    const std::size_t length = std::min(hex.size() / 2, sanja::CardUid::kMaxLength);
    for (std::size_t i = 0; i < length; ++i) {
        bytes[i] = static_cast<std::uint8_t>(std::strtoul(hex.substr(2 * i, 2).c_str(), nullptr, 16));
    }
    return sanja::CardUid(bytes, length);
}

std::string cardsToJson(const std::vector<sanja::Card>& cards) {
    Json array(cJSON_CreateArray());
    for (const sanja::Card& card : cards) {
        cJSON* object = cJSON_CreateObject();
        cJSON_AddStringToObject(object, "uid", hexOf(card.uid).c_str());
        cJSON_AddStringToObject(object, "name", card.name.c_str());
        if (const auto* folder = std::get_if<sanja::SdFolder>(&card.content)) {
            cJSON_AddStringToObject(object, "type", "sd-folder");
            cJSON_AddStringToObject(object, "path", folder->path.c_str());
        } else {
            cJSON_AddStringToObject(object, "type", "spotify");
            const auto& context = std::get<sanja::SpotifyContext>(card.content);
            cJSON_AddStringToObject(object, "uri", context.uri.c_str());
            if (!context.name.empty()) cJSON_AddStringToObject(object, "context", context.name.c_str());
        }
        cJSON_AddItemToArray(array.get(), object);
    }
    char* text = cJSON_PrintUnformatted(array.get());
    std::string result = text != nullptr ? text : "[]";
    cJSON_free(text);
    return result;
}

std::vector<sanja::Card> cardsFromJson(const std::string& text) {
    std::vector<sanja::Card> cards;
    Json array(cJSON_Parse(text.c_str()));
    const cJSON* object = nullptr;
    cJSON_ArrayForEach(object, array.get()) {
        auto string = [&](const char* key) {
            const cJSON* value = cJSON_GetObjectItemCaseSensitive(object, key);
            return cJSON_IsString(value) ? std::string(value->valuestring) : std::string();
        };
        sanja::Card card{uidOf(string("uid")), string("name"), sanja::SdFolder{string("path")}};
        if (string("type") == "spotify") card.content = sanja::SpotifyContext{string("uri"), string("context")};
        if (card.uid.length() > 0) cards.push_back(std::move(card));
    }
    return cards;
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
    ESP_RETURN_ON_ERROR(nvs_open(kPositionsNamespace, NVS_READWRITE, &positions_), kTag, "open positions");
    ESP_RETURN_ON_ERROR(nvs_open(kConfigNamespace, NVS_READWRITE, &config_), kTag, "open config");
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

std::vector<sanja::Card> NvsStorage::loadCards() {
    if (!open_) return {};
    std::size_t length = 0;
    if (nvs_get_blob(config_, kKeyCards, nullptr, &length) != ESP_OK || length == 0) return {};
    std::string text(length, '\0');
    if (nvs_get_blob(config_, kKeyCards, text.data(), &length) != ESP_OK) return {};
    return cardsFromJson(text);
}

void NvsStorage::saveCards(const std::vector<sanja::Card>& cards) {
    if (!open_) return;
    const std::string text = cardsToJson(cards);
    esp_err_t err = nvs_set_blob(config_, kKeyCards, text.data(), text.size());
    if (err == ESP_OK) err = nvs_commit(config_);
    if (err != ESP_OK) ESP_LOGE(kTag, "cannot save Cards: %s", esp_err_to_name(err));
}

std::string NvsStorage::loadConfig(const char* key) {
    if (!open_) return "";
    std::size_t length = 0;
    if (nvs_get_str(config_, key, nullptr, &length) != ESP_OK || length == 0) return "";
    std::string value(length, '\0');
    if (nvs_get_str(config_, key, value.data(), &length) != ESP_OK) return "";
    value.resize(length - 1);  // drop the terminating NUL
    return value;
}

void NvsStorage::saveConfig(const char* key, const std::string& json) {
    if (!open_) return;
    esp_err_t err = nvs_set_str(config_, key, json.c_str());
    if (err == ESP_OK) err = nvs_commit(config_);
    if (err != ESP_OK) ESP_LOGE(kTag, "cannot save %s: %s", key, esp_err_to_name(err));
}

std::vector<sanja::ParentAccount> NvsStorage::loadParentAccounts() {
    return fromJson(loadConfig(kKeyAccounts), kAccountFields);
}

void NvsStorage::saveParentAccounts(const std::vector<sanja::ParentAccount>& accounts) {
    saveConfig(kKeyAccounts, toJson(accounts, kAccountFields));
}

std::vector<sanja::Session> NvsStorage::loadSessions() { return fromJson(loadConfig(kKeySessions), kSessionFields); }

void NvsStorage::saveSessions(const std::vector<sanja::Session>& sessions) {
    saveConfig(kKeySessions, toJson(sessions, kSessionFields));
}

std::vector<sanja::WifiNetwork> NvsStorage::loadWifiNetworks() {
    return fromJson(loadConfig(kKeyWifi), kWifiFields);
}

void NvsStorage::saveWifiNetworks(const std::vector<sanja::WifiNetwork>& networks) {
    saveConfig(kKeyWifi, toJson(networks, kWifiFields));
}

// One JSON object; a field missing (e.g. saved by an older firmware) keeps
// its default. The Box Core checks the values.
std::optional<sanja::Settings> NvsStorage::loadSettings() {
    const std::string text = loadConfig(kKeySettings);
    if (text.empty()) return std::nullopt;
    Json object(cJSON_Parse(text.c_str()));
    if (!cJSON_IsObject(object.get())) return std::nullopt;
    sanja::Settings settings;
    for (const SettingsField& field : kSettingsFields) {
        const cJSON* value = cJSON_GetObjectItemCaseSensitive(object.get(), field.key);
        if (cJSON_IsNumber(value) && value->valuedouble >= 0 && value->valuedouble <= 0xFFFF) {
            field.set(settings, static_cast<std::uint16_t>(value->valuedouble));
        }
    }
    return settings;
}

void NvsStorage::saveSettings(const sanja::Settings& settings) {
    Json object(cJSON_CreateObject());
    for (const SettingsField& field : kSettingsFields) {
        cJSON_AddNumberToObject(object.get(), field.key, field.get(settings));
    }
    char* text = cJSON_PrintUnformatted(object.get());
    if (text == nullptr) return;
    saveConfig(kKeySettings, text);
    cJSON_free(text);
}

sanja::SpotifyConnection NvsStorage::loadSpotifyConnection() {
    const auto stored = fromJson(loadConfig(kKeySpotify), kSpotifyFields);
    return stored.empty() ? sanja::SpotifyConnection{} : stored.front();
}

void NvsStorage::saveSpotifyConnection(const sanja::SpotifyConnection& connection) {
    saveConfig(kKeySpotify, toJson(std::vector<sanja::SpotifyConnection>{connection}, kSpotifyFields));
}

std::string NvsStorage::loadBridgeCode() { return loadConfig(kKeyBridgeCode); }

void NvsStorage::saveBridgeCode(const std::string& code) { saveConfig(kKeyBridgeCode, code); }

std::string NvsStorage::loadSpotifyReceiverCredentials() { return loadConfig(kKeySpotifyReceiver); }

void NvsStorage::saveSpotifyReceiverCredentials(const std::string& json) { saveConfig(kKeySpotifyReceiver, json); }
