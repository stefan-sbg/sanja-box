#include "crypto.hpp"

#include <cstdint>

#include <esp_log.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

namespace {

constexpr const char* kTag = "crypto";
// Slow enough to make guessing from a stolen flash dump costly, fast enough
// that a login takes well under a second on the ESP32.
constexpr unsigned int kPbkdf2Iterations = 10000;

std::string toHex(const std::uint8_t* bytes, std::size_t length) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(length * 2);
    for (std::size_t i = 0; i < length; ++i) {
        hex += kDigits[bytes[i] >> 4];
        hex += kDigits[bytes[i] & 0x0f];
    }
    return hex;
}

}  // namespace

std::string EspCrypto::randomToken() {
    std::uint8_t bytes[16];
    esp_fill_random(bytes, sizeof(bytes));
    return toHex(bytes, sizeof(bytes));
}

std::string EspCrypto::hashPassword(const std::string& password, const std::string& salt) {
    std::uint8_t key[32];
    const int result = mbedtls_pkcs5_pbkdf2_hmac_ext(
        MBEDTLS_MD_SHA256, reinterpret_cast<const unsigned char*>(password.data()), password.size(),
        reinterpret_cast<const unsigned char*>(salt.data()), salt.size(), kPbkdf2Iterations, sizeof(key), key);
    if (result != 0) {
        ESP_LOGE(kTag, "PBKDF2 failed: %d", result);
        return "";  // never matches a stored hash
    }
    return toHex(key, sizeof(key));
}
