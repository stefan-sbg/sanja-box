#include "crypto.hpp"

#include <cstdint>

#include <esp_log.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/sha256.h>

namespace {

constexpr const char* kTag = "crypto";
// Slow enough to make guessing from a stolen flash dump costly, fast enough
// that logging in takes well under a second on the ESP32.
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

std::string EspCrypto::sha256(const std::string& data) {
    unsigned char digest[32];
    const int result =
        mbedtls_sha256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), digest, 0 /* SHA-256 */);
    if (result != 0) ESP_LOGE(kTag, "SHA-256 failed: %d", result);
    return std::string(reinterpret_cast<const char*>(digest), sizeof(digest));
}
