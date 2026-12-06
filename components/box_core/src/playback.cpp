#include "playback.hpp"

#include <algorithm>

namespace sanja {

namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool endsWithMp3(const std::string& name) {
    static const std::string kExtension = ".mp3";
    if (name.size() <= kExtension.size()) return false;
    return std::equal(kExtension.begin(), kExtension.end(), name.end() - kExtension.size(),
                      [](char ext, char c) { return ext == lower(c); });
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// File-name order as file managers show it: case is ignored and runs of
// digits compare by value, so "2 x.mp3" comes before "10 x.mp3". Ties (names
// that differ only in case or leading zeros) fall back to byte order.
bool fileNameLess(const std::string& a, const std::string& b) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (isDigit(a[i]) && isDigit(b[j])) {
            while (i < a.size() && a[i] == '0') ++i;
            while (j < b.size() && b[j] == '0') ++j;
            std::size_t endA = i;
            std::size_t endB = j;
            while (endA < a.size() && isDigit(a[endA])) ++endA;
            while (endB < b.size() && isDigit(b[endB])) ++endB;
            const std::size_t lengthA = endA - i;
            const std::size_t lengthB = endB - j;
            if (lengthA != lengthB) return lengthA < lengthB;
            const int cmp = a.compare(i, lengthA, b, j, lengthB);
            if (cmp != 0) return cmp < 0;
            i = endA;
            j = endB;
            continue;
        }
        const char ca = lower(a[i]);
        const char cb = lower(b[j]);
        if (ca != cb) return static_cast<unsigned char>(ca) < static_cast<unsigned char>(cb);
        ++i;
        ++j;
    }
    if (i < a.size() || j < b.size()) return j < b.size();
    return a < b;
}

// A track is an MP3 file directly in the folder. Hidden files are skipped,
// including the "._name" files macOS leaves when copying to FAT.
bool isTrack(const SdEntry& entry) {
    return !entry.isFolder && !entry.name.empty() && entry.name.front() != '.' && endsWithMp3(entry.name);
}

// The tracks of an SD Folder as full paths, in file-name order.
std::vector<std::string> tracksOf(const SdFolder& folder, const std::vector<SdEntry>& entries) {
    std::vector<std::string> names;
    for (const auto& entry : entries) {
        if (isTrack(entry)) names.push_back(entry.name);
    }
    std::sort(names.begin(), names.end(), fileNameLess);
    std::vector<std::string> tracks;
    for (const auto& name : names) tracks.push_back(folder.path + "/" + name);
    return tracks;
}

}  // namespace

void Playback::cardPlaced(const Card& card) {
    if (state_ == State::Playing && card.uid == cardUid_) return;
    if (state_ == State::Paused && card.uid == cardUid_) {
        if (trackFinished_) {
            playNextTrack();
        } else {
            state_ = State::Playing;
            player_.resume();
        }
        return;
    }
    const auto* folder = std::get_if<SdFolder>(&card.content);
    if (folder == nullptr) return;
    auto tracks = tracksOf(*folder, sdFiles_.list(folder->path));
    if (tracks.empty()) return;
    if (state_ == State::Playing) positionKeeper_.keep(position());  // of the Card switched away from
    tracks_ = std::move(tracks);
    cardUid_ = card.uid;
    const Position position = positionKeeper_.recall(card.uid);
    if (position.trackIndex < tracks_.size()) {
        playTrack(position.trackIndex, position.offsetMs);
    } else {
        playTrack(0);  // files were removed from the folder since
    }
}

void Playback::cardRemoved() {
    if (state_ != State::Playing) return;
    state_ = State::Paused;
    player_.pause();
    positionKeeper_.keep(position());
}

void Playback::positionUpdate(std::uint32_t playId, std::uint32_t offsetMs) {
    if (state_ != State::Playing || playId != playId_) return;
    offsetMs_ = offsetMs;
    positionKeeper_.playing(position());
}

void Playback::trackEnded(std::uint32_t playId) {
    if (state_ == State::Stopped || playId != playId_) return;  // about a track we moved away from
    if (state_ == State::Paused) {
        // The track ran out just before the Player got the pause: the next
        // placement continues with the next track, or from the beginning.
        trackFinished_ = true;
        if (trackIndex_ + 1 < tracks_.size()) {
            positionKeeper_.keep(Position{static_cast<std::uint32_t>(trackIndex_ + 1), 0});
        } else {
            positionKeeper_.forget();
        }
        return;
    }
    playNextTrack();
}

void Playback::playNextTrack() {
    if (trackIndex_ + 1 < tracks_.size()) {
        playTrack(trackIndex_ + 1);
    } else {
        // The Content ended: next time the Card starts from the beginning.
        tracks_.clear();
        state_ = State::Stopped;
        player_.stop();
        positionKeeper_.forget();
    }
}

void Playback::playTrack(std::size_t index, std::uint32_t offsetMs) {
    trackIndex_ = index;
    offsetMs_ = offsetMs;
    trackFinished_ = false;
    state_ = State::Playing;
    player_.play(tracks_[index], ++playId_, offsetMs);
}

Position Playback::position() const { return Position{static_cast<std::uint32_t>(trackIndex_), offsetMs_}; }

}  // namespace sanja
