#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <variant>

namespace sanja {

// The UID that identifies a Card. ISO 14443A UIDs are 4, 7 or 10 bytes.
// Trivially copyable so that events carrying it fit a FreeRTOS queue.
class CardUid {
public:
    static constexpr std::size_t kMaxLength = 10;

    CardUid() = default;
    CardUid(std::initializer_list<std::uint8_t> bytes) : CardUid(bytes.begin(), bytes.size()) {}
    CardUid(const std::uint8_t* bytes, std::size_t length)
        : length_(static_cast<std::uint8_t>(std::min(length, kMaxLength))) {
        std::copy(bytes, bytes + length_, bytes_.begin());
    }

    std::size_t length() const { return length_; }
    const std::uint8_t* data() const { return bytes_.data(); }

    friend bool operator==(const CardUid& a, const CardUid& b) {
        return a.length_ == b.length_ && std::equal(a.bytes_.begin(), a.bytes_.begin() + a.length_, b.bytes_.begin());
    }
    friend bool operator!=(const CardUid& a, const CardUid& b) { return !(a == b); }

private:
    std::array<std::uint8_t, kMaxLength> bytes_{};
    std::uint8_t length_ = 0;
};

// Content made of the MP3 files in one folder on the SD card.
struct SdFolder {
    std::string path;
};

// Content that is a Spotify playlist, album or show, e.g. "spotify:album:...".
struct SpotifyContext {
    std::string uri;
};

// What a Card plays.
using Content = std::variant<SdFolder, SpotifyContext>;

// A known Card: its UID, the name a Parent gave it and its Content.
struct Card {
    CardUid uid;
    std::string name;
    Content content;
};

}  // namespace sanja
