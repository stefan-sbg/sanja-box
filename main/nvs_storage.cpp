#include "nvs_storage.hpp"

#include <initializer_list>
#include <memory>
#include <utility>

#include <cJSON.h>
#include <esp_log.h>
#include <nvs_flash.h>

namespace {

constexpr const char* kTag = "nvs_storage";
constexpr const char* kNamespace = "sanja";
constexpr const char* kKeyAccounts = "accounts";
constexpr const char* kKeySessions = "sessions";
constexpr const char* kKeyWifi = "wifi";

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
const Fields<sanja::WifiNetwork> kWifiFields = {
    {"ssid", &sanja::WifiNetwork::ssid},
    {"password", &sanja::WifiNetwork::password},
};

}  // namespace

esp_err_t NvsStorage::init() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kTag, "NVS layout incompatible, erasing");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) return err;
    return nvs_open(kNamespace, NVS_READWRITE, &handle_);
}

std::string NvsStorage::load(const char* key) {
    std::size_t length = 0;
    if (nvs_get_str(handle_, key, nullptr, &length) != ESP_OK || length == 0) return "";
    std::string value(length, '\0');
    if (nvs_get_str(handle_, key, value.data(), &length) != ESP_OK) return "";
    value.resize(length - 1);  // drop the terminating NUL
    return value;
}

void NvsStorage::save(const char* key, const std::string& json) {
    esp_err_t err = nvs_set_str(handle_, key, json.c_str());
    if (err == ESP_OK) err = nvs_commit(handle_);
    if (err != ESP_OK) ESP_LOGE(kTag, "saving %s failed: %s", key, esp_err_to_name(err));
}

std::vector<sanja::ParentAccount> NvsStorage::loadParentAccounts() {
    return fromJson(load(kKeyAccounts), kAccountFields);
}

void NvsStorage::saveParentAccounts(const std::vector<sanja::ParentAccount>& accounts) {
    save(kKeyAccounts, toJson(accounts, kAccountFields));
}

std::vector<sanja::Session> NvsStorage::loadSessions() { return fromJson(load(kKeySessions), kSessionFields); }

void NvsStorage::saveSessions(const std::vector<sanja::Session>& sessions) {
    save(kKeySessions, toJson(sessions, kSessionFields));
}

std::vector<sanja::WifiNetwork> NvsStorage::loadWifiNetworks() { return fromJson(load(kKeyWifi), kWifiFields); }

void NvsStorage::saveWifiNetworks(const std::vector<sanja::WifiNetwork>& networks) {
    save(kKeyWifi, toJson(networks, kWifiFields));
}
