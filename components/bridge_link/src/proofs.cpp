#include "proofs.hpp"

#include <mbedtls/md.h>
extern "C" {  // the only mbedtls header here that does not say so itself
#include <mbedtls/constant_time.h>
}

namespace sanja {

namespace {

constexpr char kVersion = 1;
constexpr std::size_t kProofBytes = 32;

// The label differs per side, so neither can answer with the other's proof.
std::string proof(const std::string& label, const std::string& code, const std::string& boxNonce,
                  const std::string& bridgeNonce) {
    const std::string message = label + kVersion + boxNonce + bridgeNonce;
    std::string mac(kProofBytes, '\0');
    const int result = mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                                       reinterpret_cast<const unsigned char*>(code.data()), code.size(),
                                       reinterpret_cast<const unsigned char*>(message.data()), message.size(),
                                       reinterpret_cast<unsigned char*>(mac.data()));
    return result == 0 ? mac : "";
}

}  // namespace

std::string boxProof(const std::string& code, const std::string& boxNonce, const std::string& bridgeNonce) {
    return proof("sanja-bridge-link box", code, boxNonce, bridgeNonce);
}

std::string bridgeProof(const std::string& code, const std::string& boxNonce, const std::string& bridgeNonce) {
    return proof("sanja-bridge-link bridge", code, boxNonce, bridgeNonce);
}

bool sameProof(const std::string& expected, const std::string& actual) {
    return expected.size() == kProofBytes && actual.size() == kProofBytes &&
           mbedtls_ct_memcmp(expected.data(), actual.data(), kProofBytes) == 0;
}

}  // namespace sanja
