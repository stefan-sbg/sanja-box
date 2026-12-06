#pragma once

#include <cstddef>
#include <string>

namespace sanja {

// SD Folders as the Parents manage them in the Web App. An SD Folder is a
// folder at the root of the SD card, named e.g. "Bobo"; a Card refers to it
// by its path, "/Bobo".

// One SD Folder in the list of all SD Folders.
struct SdFolderSummary {
    std::string name;
    std::size_t tracks = 0;  // MP3 files that play when a Card uses the folder
};

}  // namespace sanja
