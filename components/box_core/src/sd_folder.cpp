#include "sd_folder.hpp"

#include <algorithm>

namespace sanja {

namespace {

// Folders deeper than this below the root are not looked into.
constexpr int kMaxFolderDepth = 4;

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

bool isHidden(const std::string& name) { return name.empty() || name.front() == '.'; }

void collectFolders(SdFiles& sdFiles, const std::string& path, int depth, std::vector<std::string>& folders) {
    const auto entries = sdFiles.list(path.empty() ? "/" : path);
    if (!path.empty() && !tracksOf(SdFolder{path}, entries).empty()) folders.push_back(path);
    if (depth >= kMaxFolderDepth) return;
    std::vector<std::string> names;
    for (const auto& entry : entries) {
        if (entry.isFolder && !isHidden(entry.name)) names.push_back(entry.name);
    }
    std::sort(names.begin(), names.end(), fileNameLess);
    for (const auto& name : names) collectFolders(sdFiles, path + "/" + name, depth + 1, folders);
}

}  // namespace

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


std::vector<std::string> playableFolders(SdFiles& sdFiles) {
    std::vector<std::string> folders;
    collectFolders(sdFiles, "", 0, folders);
    return folders;
}

}  // namespace sanja
