#pragma once

#include <string>

#include "box_core/ports.hpp"

// Crypto port: hardware random numbers and PBKDF2-HMAC-SHA256 from mbedtls.
// esp_fill_random is truly random while the radio is on, which it always is.
class EspCrypto : public sanja::Crypto {
public:
    std::string randomToken() override;
    std::string hashPassword(const std::string& password, const std::string& salt) override;
};
