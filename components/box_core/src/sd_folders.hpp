#pragma once

#include <cstddef>
#include <cstdint>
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
    // Accepts an upload of a new MP3 into an SD Folder: an existing file is
    // never replaced.
    SdUploadStart startUpload(const std::string& folder, const std::string& file, std::size_t size,
                              KeepAwake keepAwake);
    std::uint64_t freeBytes();

    // Deleting goes in two steps, so that playback can let go of the files
    // first. The path of an existing SD Folder or a visible file in one, by
    // exact name; nothing if there is none.
    std::optional<std::string> folderPath(const std::string& folder);
    std::optional<std::string> filePath(const std::string& folder, const std::string& file);
    // Deletes a file, or a folder with everything in it.
    SdOutcome remove(const std::string& path);

private:
    // Whether the folder holds an entry of this name in any case (FAT
    // ignores case).
    bool contains(const std::string& folderPath, const std::string& name);
    bool exists(const std::string& folder);

    SdFiles& sdFiles_;
};

}  // namespace sanja
