#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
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

    friend bool operator==(const SdFolder& a, const SdFolder& b) { return a.path == b.path; }
    friend bool operator!=(const SdFolder& a, const SdFolder& b) { return !(a == b); }
};

// Content that is a Spotify playlist, album or show, e.g. "spotify:album:...".
struct SpotifyContext {
    std::string uri;
    // The Context's name at Spotify, as the Web App looked it up when the
    // Parent assigned it; only shown, may be empty.
    std::string name = {};

    // The same Context, whatever name it was shown with.
    friend bool operator==(const SpotifyContext& a, const SpotifyContext& b) { return a.uri == b.uri; }
    friend bool operator!=(const SpotifyContext& a, const SpotifyContext& b) { return !(a == b); }
};

// What a Card plays. Two Contents are equal if they play the same.
using Content = std::variant<SdFolder, SpotifyContext>;

// A known Card: its UID, the name a Parent gave it and its Content.
struct Card {
    CardUid uid;
    std::string name;
    Content content;
};

// A known Card as the Web App lists it.
struct CardStatus {
    Card card;
    // Its Content cannot play: the SD Folder is gone or has no MP3 files.
    bool contentMissing = false;
};

// Learning a Card ("Card hinzufügen"): the box waits for a Card to be placed
// and holds it, without playing it, until the Parent assigns it.
enum class LearningState {
    Off,
    Waiting,  // waiting for a Card to be placed
    Placed,   // a Card was placed; see LearningStatus::uid
};

struct LearningStatus {
    LearningState state = LearningState::Off;
    CardUid uid;                            // when Placed
    std::optional<std::string> knownName;  // when Placed and the box knows the Card already
};

// Outcome of saving (assigning, renaming, reassigning) or importing Cards.
enum class CardChange {
    Created,  // a new Card is known now
    Updated,  // a known Card was changed (or, for an import, all were saved)
    Invalid,  // name or Content does not meet the rules; nothing changed
    Full,     // the box knows as many Cards as it can keep; nothing changed
};

}  // namespace sanja
