#include "bridge_pairing.hpp"

#include <cstddef>

namespace sanja {

namespace {

// As the bridge makes its codes (bridge/sanja_bridge/pairing_code.py):
// without I, O, 0 and 1, which are easily mistaken for each other.
constexpr const char* kCodeAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
constexpr std::size_t kCodeLength = 12;

// The code in upper case without spaces and dashes; empty if malformed.
std::string normalised(const std::string& typed) {
    const std::string alphabet = kCodeAlphabet;
    std::string code;
    for (char c : typed) {
        if (c == ' ' || c == '-') continue;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (code.size() == kCodeLength || alphabet.find(c) == std::string::npos) return "";
        code += c;
    }
    return code.size() == kCodeLength ? code : "";
}

}  // namespace

BridgePairing::BridgePairing(Storage& storage, BridgePort* bridge)
    : storage_(storage), bridge_(bridge), code_(bridge != nullptr ? storage.loadBridgeCode() : "") {}

void BridgePairing::start() {
    if (!code_.empty()) bridge_->connect(code_);
}

BridgeState BridgePairing::state() const {
    if (code_.empty()) return BridgeState::NotPaired;
    switch (bridge_->status()) {
        case BridgeConnection::Connecting: return BridgeState::Connecting;
        case BridgeConnection::Unreachable: return BridgeState::Unreachable;
        case BridgeConnection::WrongCode: return BridgeState::WrongCode;
        case BridgeConnection::Incompatible: return BridgeState::Incompatible;
        case BridgeConnection::NotLoggedIn: return BridgeState::NotLoggedIn;
        case BridgeConnection::Ready: return BridgeState::Ready;
    }
    return BridgeState::Unreachable;
}

std::optional<int> BridgePairing::soloistDaysLeft() const {
    return code_.empty() ? std::nullopt : bridge_->soloistDaysLeft();
}

bool BridgePairing::pair(const std::string& typedCode) {
    const std::string code = normalised(typedCode);
    if (bridge_ == nullptr || code.empty()) return false;
    if (code != code_) {
        code_ = code;
        storage_.saveBridgeCode(code_);
    }
    // Also with the same code: the Parent wants it to try again now.
    bridge_->connect(code_);
    return true;
}

void BridgePairing::unpair() {
    if (code_.empty()) return;
    code_.clear();
    storage_.saveBridgeCode(code_);
    bridge_->disconnect();
}

}  // namespace sanja
