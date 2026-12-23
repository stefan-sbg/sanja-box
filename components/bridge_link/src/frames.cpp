#include "bridge_link/frames.hpp"

namespace sanja {

namespace {
constexpr std::size_t kHeaderBytes = 8;  // type, flags, payload length (2), stream number (4)
}  // namespace

std::string encodeLinkFrame(const LinkFrame& frame) {
    const std::size_t length = frame.payload.size();
    std::string bytes;
    bytes.reserve(kHeaderBytes + length);
    bytes += static_cast<char>(frame.type);
    bytes += '\0';
    bytes += static_cast<char>(length >> 8);
    bytes += static_cast<char>(length);
    for (int shift = 24; shift >= 0; shift -= 8) bytes += static_cast<char>(frame.stream >> shift);
    return bytes + frame.payload;
}

void LinkFrameReader::feed(const std::uint8_t* data, std::size_t size) {
    buffer_.erase(0, start_);
    start_ = 0;
    if (!broken_) buffer_.append(reinterpret_cast<const char*>(data), size);
}

std::optional<LinkFrame> LinkFrameReader::next() {
    if (broken_ || buffer_.size() - start_ < kHeaderBytes) return std::nullopt;
    const auto byte = [this](std::size_t i) {
        return static_cast<std::uint32_t>(static_cast<std::uint8_t>(buffer_[start_ + i]));
    };
    const std::size_t length = byte(2) << 8 | byte(3);
    if (length > maxPayload_) {
        broken_ = true;
        return std::nullopt;
    }
    if (buffer_.size() - start_ < kHeaderBytes + length) return std::nullopt;
    LinkFrame frame{static_cast<std::uint8_t>(byte(0)), byte(4) << 24 | byte(5) << 16 | byte(6) << 8 | byte(7),
                    buffer_.substr(start_ + kHeaderBytes, length)};
    start_ += kHeaderBytes + length;
    return frame;
}

}  // namespace sanja
