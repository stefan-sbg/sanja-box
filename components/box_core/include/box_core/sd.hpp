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

// Outcome of changing an SD Folder or its files.
enum class SdOutcome {
    Ok,
    Invalid,   // the name breaks the naming rules, or the file is not an MP3
    NotFound,  // no such folder or file
    Exists,    // a folder or file of that name is already there
    NoSpace,   // the upload is larger than the free space on the SD card
    Failed,    // the SD card could not do it (missing, full, broken)
};

}  // namespace sanja
