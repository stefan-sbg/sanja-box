#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace sanja {

// The frames everything on the link travels in (docs/bridge-link.md).
enum LinkFrameType : std::uint8_t {
    kLinkHello = 0x01,
    kLinkChallenge = 0x02,
    kLinkProof = 0x03,
    kLinkWelcome = 0x04,
    kLinkRefused = 0x05,
    kLinkHeartbeat = 0x10,
    kLinkControl = 0x11,
    kLinkSound = 0x20,
    kLinkMarker = 0x21,
    kLinkCredit = 0x22,
};

constexpr std::size_t kLinkMaxHandshakePayload = 256;  // from a peer that has not proved anything yet
constexpr std::size_t kLinkMaxPayload = 4096;

struct LinkFrame {
    std::uint8_t type = 0;
    std::uint32_t stream = 0;
    std::string payload;  // raw bytes
};

std::string encodeLinkFrame(const LinkFrame& frame);

// Cuts the received bytes into frames, however TCP has split them.
class LinkFrameReader {
public:
    void feed(const std::uint8_t* data, std::size_t size);
    // The next complete frame. Call it until it returns nothing before
    // feeding more, so that at most one unfinished frame is buffered.
    std::optional<LinkFrame> next();
    // A frame was longer than allowed: nothing after it can be read.
    bool broken() const { return broken_; }
    void setMaxPayload(std::size_t bytes) { maxPayload_ = bytes; }

private:
    std::string buffer_;
    std::size_t start_ = 0;  // of the next frame in buffer_
    std::size_t maxPayload_ = kLinkMaxHandshakePayload;
    bool broken_ = false;
};

}  // namespace sanja
