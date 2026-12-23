#include "bridge_link/box_link.hpp"

#include <memory>

#include "cJSON.h"
#include "proofs.hpp"

namespace sanja {

namespace {

const std::string kMagic = "SNJB";
constexpr char kVersion = 1;
constexpr std::size_t kNonceBytes = 32;

constexpr std::uint32_t kMostDays = 1000;  // Soloist's builds last 90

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
using Json = std::unique_ptr<cJSON, JsonDeleter>;

Json parse(const std::string& payload) { return Json(cJSON_ParseWithLength(payload.data(), payload.size())); }

// Empty if it is missing or no string.
std::string textOf(const Json& message, const char* name) {
    const cJSON* field = cJSON_GetObjectItemCaseSensitive(message.get(), name);
    return cJSON_IsString(field) ? field->valuestring : "";
}

std::string typeOf(const Json& message) { return textOf(message, "type"); }

// A field that is a whole number or, if optional, may be missing (0).
bool readNumber(const Json& message, const char* name, bool optional, std::uint32_t& value) {
    const cJSON* field = cJSON_GetObjectItemCaseSensitive(message.get(), name);
    if (field == nullptr) return optional;
    if (!cJSON_IsNumber(field) || !(field->valuedouble >= 0 && field->valuedouble <= UINT32_MAX)) return false;
    value = static_cast<std::uint32_t>(field->valuedouble);
    return true;
}

}  // namespace

BoxLink::BoxLink(std::string code, const LinkNonce& nonce, std::uint32_t nowMs)
    : code_(std::move(code)), nonce_(nonce), startedMs_(nowMs), heardMs_(nowMs), heartbeatMs_(nowMs) {
    put(kLinkHello, kMagic + kVersion + std::string(nonce_.begin(), nonce_.end()));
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
        put(kLinkHeartbeat, "");
    }
}

std::string BoxLink::takeOutput() {
    std::string output;
    output.swap(output_);
    return output;
}

void BoxLink::handle(const LinkFrame& frame) {
    if (open_) {
        if (frame.type == kLinkControl) {
            control(frame.stream, frame.payload);
        } else if (frame.type == kLinkSound && sound_ != nullptr) {
            const auto* data = reinterpret_cast<const std::uint8_t*>(frame.payload.data());
            if (!sound_->sound(frame.stream, data, frame.payload.size())) end_ = LinkEnd::Lost;
        } else if (frame.type == kLinkMarker && sound_ != nullptr) {
            marker(frame.stream, frame.payload);
        }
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
        put(kLinkProof, boxProof(code_, std::string(nonce_.begin(), nonce_.end()), bridgeNonce_));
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

void BoxLink::control(std::uint32_t stream, const std::string& payload) {
    const Json message = parse(payload);
    if (!message) {
        end_ = LinkEnd::Lost;
        return;
    }
    const std::string type = typeOf(message);
    if (type == "lost" && sound_ != nullptr) sound_->lost(stream, textOf(message, "reason") == "takeover");
    if (type != "spotify") return;
    const cJSON* loggedIn = cJSON_GetObjectItemCaseSensitive(message.get(), "loggedIn");
    if (cJSON_IsBool(loggedIn)) spotifyLoggedIn_ = cJSON_IsTrue(loggedIn);
    // Every message says all there is to know, so a missing number is unknown.
    std::uint32_t days = 0;
    const bool known = readNumber(message, "soloistDaysLeft", false, days) && days <= kMostDays;
    soloistDaysLeft_ = known ? std::optional<int>(static_cast<int>(days)) : std::nullopt;
}

void BoxLink::marker(std::uint32_t stream, const std::string& payload) {
    const Json message = parse(payload);
    const std::string type = typeOf(message);
    if (message && type != "track" && type != "end") return;  // of a later bridge
    SoundMarker marker;
    marker.end = type == "end";
    const bool understood =
        message && (marker.end || (readNumber(message, "index", false, marker.track.index) &&
                                   readNumber(message, "offsetMs", true, marker.track.offsetMs) &&
                                   readNumber(message, "durationMs", true, marker.track.durationMs)));
    if (!understood || !sound_->marker(stream, marker)) end_ = LinkEnd::Lost;
}

void BoxLink::send(const LinkFrame& frame) {
    if (isOpen()) output_ += encodeLinkFrame(frame);
}

void BoxLink::put(std::uint8_t type, const std::string& payload) {
    output_ += encodeLinkFrame(LinkFrame{type, 0, payload});
}

}  // namespace sanja
