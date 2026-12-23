#pragma once

#include <string>

namespace sanja {

constexpr char kLinkVersion = 1;  // of the link; part of the proofs

// The proofs that a side of the link knows the Pairing Code
// (docs/bridge-link.md), as 32 raw bytes. message parts: the label of the
// side, the version, both nonces. Empty if it could not be computed.
std::string boxProof(const std::string& code, const std::string& boxNonce, const std::string& bridgeNonce);
std::string bridgeProof(const std::string& code, const std::string& boxNonce, const std::string& bridgeNonce);
// Compares in constant time; an empty proof equals nothing.
bool sameProof(const std::string& expected, const std::string& actual);

}  // namespace sanja
