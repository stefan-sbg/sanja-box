#include "bridge_link/box_link.hpp"

#include <memory>

#include "cJSON.h"
#include "proofs.hpp"

namespace sanja {

namespace {

const std::string kMagic = "SNJB";
constexpr char kVersion = 1;
constexpr std::size_t kNonceBytes = 32;

constexpr std::uint32_t kHandshakeMs = 5000;
constexpr std::uint32_t kHeartbeatMs = 5000;
constexpr std::uint32_t kSilenceMs = 15000;

// Reasons in a refusal.
constexpr std::uint8_t kUnknownVersion = 1;
constexpr std::uint8_t kWrongCode = 2;
constexpr std::uint8_t kTooManyAttempts = 3;

bool startsWithMagic(const std::string& payload) {
    return payload.size() > kMagic.size() && payload.compare(0, kMagic.size(), kMagic) == 0;
}

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};

}  // namespace

BoxLink::BoxLink(std::string code, const LinkNonce& nonce, std::uint32_t nowMs)
    : code_(std::move(code)), nonce_(nonce), startedMs_(nowMs), heardMs_(nowMs), heartbeatMs_(nowMs) {
    send(kLinkHello, kMagic + kVersion + std::string(nonce_.begin(), nonce_.end()));
}

void BoxLink::received(const std::uint8_t* data, std::size_t size, std::uint32_t nowMs) {
    heardMs_ = nowMs;
    reader_.feed(data, size);
    while (!end_) {
        const auto frame = reader_.next();
        if (!frame) break;
        handle(*frame);
    }
    if (!end_ && reader_.broken()) end_ = LinkEnd::Lost;
}

void BoxLink::tick(std::uint32_t nowMs) {
    if (end_) return;
    if (!open_) {
        if (nowMs - startedMs_ >= kHandshakeMs) end_ = LinkEnd::Lost;
        return;
    }
    if (nowMs - heardMs_ >= kSilenceMs) {
        end_ = LinkEnd::Lost;
    } else if (nowMs - heartbeatMs_ >= kHeartbeatMs) {
        heartbeatMs_ = nowMs;
        send(kLinkHeartbeat, "");
    }
}

std::string BoxLink::takeOutput() {
    std::string output;
    output.swap(output_);
    return output;
}

void BoxLink::handle(const LinkFrame& frame) {
    if (open_) {
        if (frame.type == kLinkControl) control(frame.payload);
        return;  // others are of a later bridge
    }
    if (frame.type == kLinkRefused) {
        refused(frame.payload);
    } else if (frame.type == kLinkChallenge && bridgeNonce_.empty()) {
        answerChallenge(frame.payload);
    } else if (frame.type == kLinkWelcome && !bridgeNonce_.empty()) {
        checkWelcome(frame.payload);
    } else {
        end_ = LinkEnd::Lost;
    }
}

void BoxLink::answerChallenge(const std::string& payload) {
    if (!startsWithMagic(payload)) {
        end_ = LinkEnd::Lost;
    } else if (payload[kMagic.size()] != kVersion) {
        end_ = LinkEnd::Incompatible;
    } else if (payload.size() != kMagic.size() + 1 + kNonceBytes) {
        end_ = LinkEnd::Lost;
    } else {
        bridgeNonce_ = payload.substr(kMagic.size() + 1);
        send(kLinkProof, boxProof(code_, std::string(nonce_.begin(), nonce_.end()), bridgeNonce_));
    }
}

void BoxLink::checkWelcome(const std::string& payload) {
    if (!sameProof(bridgeProof(code_, std::string(nonce_.begin(), nonce_.end()), bridgeNonce_), payload)) {
        end_ = LinkEnd::WrongCode;
        return;
    }
    open_ = true;
    heartbeatMs_ = heardMs_;
    reader_.setMaxPayload(kLinkMaxPayload);
}

void BoxLink::refused(const std::string& payload) {
    const std::size_t at = kMagic.size() + 1;  // after the bridge's version
    if (!startsWithMagic(payload) || payload.size() < at + 3) {
        end_ = LinkEnd::Lost;
        return;
    }
    const auto byte = [&payload](std::size_t i) { return static_cast<std::uint8_t>(payload[i]); };
    switch (byte(at)) {
        case kUnknownVersion: end_ = LinkEnd::Incompatible; break;
        case kWrongCode: end_ = LinkEnd::WrongCode; break;
        case kTooManyAttempts:
            end_ = LinkEnd::TooManyAttempts;
            retryAfterMs_ = (byte(at + 1) * 256u + byte(at + 2)) * 1000;
            break;
        default: end_ = LinkEnd::Lost;
    }
}

void BoxLink::control(const std::string& payload) {
    const std::unique_ptr<cJSON, JsonDeleter> json(cJSON_ParseWithLength(payload.data(), payload.size()));
    if (!json) {
        end_ = LinkEnd::Lost;
        return;
    }
    const cJSON* type = cJSON_GetObjectItemCaseSensitive(json.get(), "type");
    if (!cJSON_IsString(type) || std::string(type->valuestring) != "spotify") return;
    const cJSON* loggedIn = cJSON_GetObjectItemCaseSensitive(json.get(), "loggedIn");
    if (cJSON_IsBool(loggedIn)) spotifyLoggedIn_ = cJSON_IsTrue(loggedIn);
}

void BoxLink::send(std::uint8_t type, const std::string& payload) {
    output_ += encodeLinkFrame(LinkFrame{type, 0, payload});
}

}  // namespace sanja
