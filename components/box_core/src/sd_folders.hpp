#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "box_core/ports.hpp"
#include "box_core/sd.hpp"

namespace sanja {

// SD Folder management: what the Web App's SD section shows and changes on
// the SD card. SD Folders are the folders at the SD card's root; the Web App
// names them without the leading "/".
class SdFolders {
public:
    // Name limits keep a track's full path (mount point included) well
    // within what the Player and FAT accept.
    static constexpr std::size_t kMaxFolderNameBytes = 64;
    static constexpr std::size_t kMaxFileNameBytes = 120;

    explicit SdFolders(SdFiles& sdFiles) : sdFiles_(sdFiles) {}

    // All SD Folders in file-name order.
    std::vector<SdFolderSummary> list();
    // The visible files of an SD Folder in file-name order; nothing if there
    // is no such folder.
    std::optional<std::vector<std::string>> files(const std::string& folder);
    SdOutcome create(const std::string& folder);

private:
    // The name of the folder on the SD card that has this name in any case
    // (FAT ignores case), if there is one.
    std::optional<std::string> find(const std::string& folder);
    bool exists(const std::string& folder);

    SdFiles& sdFiles_;
};

}  // namespace sanja
