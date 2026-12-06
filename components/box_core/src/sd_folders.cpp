#include "sd_folders.hpp"

#include <algorithm>

#include "file_names.hpp"

namespace sanja {

namespace {

std::string pathOf(const std::string& folder) { return "/" + folder; }

}  // namespace

bool SdFolders::exists(const std::string& folder) {
    if (!isValidName(folder, kMaxFolderNameBytes)) return false;
    const auto root = sdFiles_.list("/");
    return std::any_of(root.begin(), root.end(),
                       [&](const SdEntry& entry) { return entry.isFolder && entry.name == folder; });
}

std::vector<SdFolderSummary> SdFolders::list() {
    std::vector<SdFolderSummary> folders;
    for (const auto& entry : sdFiles_.list("/")) {
        if (!entry.isFolder || !isVisible(entry)) continue;
        SdFolderSummary folder{entry.name, 0};
        for (const auto& inside : sdFiles_.list(pathOf(entry.name))) {
            if (isTrack(inside)) ++folder.tracks;
        }
        folders.push_back(folder);
    }
    std::sort(folders.begin(), folders.end(),
              [](const SdFolderSummary& a, const SdFolderSummary& b) { return fileNameLess(a.name, b.name); });
    return folders;
}

std::optional<std::vector<std::string>> SdFolders::files(const std::string& folder) {
    if (!exists(folder)) return std::nullopt;
    std::vector<std::string> names;
    for (const auto& entry : sdFiles_.list(pathOf(folder))) {
        if (!entry.isFolder && isVisible(entry)) names.push_back(entry.name);
    }
    std::sort(names.begin(), names.end(), fileNameLess);
    return names;
}

}  // namespace sanja
