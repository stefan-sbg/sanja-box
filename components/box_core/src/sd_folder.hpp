#pragma once

#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// What an SD Folder holds, read through the SdFiles port.

// The tracks of an SD Folder as full paths, in file-name order: the MP3
// files directly in the folder; subfolders and hidden files are skipped.
std::vector<std::string> tracksOf(const SdFolder& folder, const std::vector<SdEntry>& entries);

// The folders on the SD card that hold tracks, as absolute paths in
// file-name order, down to a few levels below the root.
std::vector<std::string> playableFolders(SdFiles& sdFiles);

}  // namespace sanja
