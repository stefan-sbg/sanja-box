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
    std::sort(names.begin(), names.end());
    std::vector<std::string> tracks;
    for (const auto& name : names) tracks.push_back(folder.path + "/" + name);
    return tracks;
}

}  // namespace

void Playback::cardPlaced(const Card& card) {
    const auto* folder = std::get_if<SdFolder>(&card.content);
    if (folder == nullptr) return;
    tracks_ = tracksOf(*folder, sdFiles_.list(folder->path));
    if (!tracks_.empty()) playTrack(0);
}

void Playback::trackEnded(std::uint32_t) {
    if (trackIndex_ + 1 < tracks_.size()) playTrack(trackIndex_ + 1);
}

void Playback::playTrack(std::size_t index) {
    trackIndex_ = index;
    player_.play(tracks_[index], ++playId_);
}

}  // namespace sanja
