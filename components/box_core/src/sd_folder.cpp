#include "sd_folder.hpp"

#include <algorithm>

#include "file_names.hpp"

namespace sanja {

namespace {

// Folders deeper than this below the root are not looked into.
constexpr int kMaxFolderDepth = 4;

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
