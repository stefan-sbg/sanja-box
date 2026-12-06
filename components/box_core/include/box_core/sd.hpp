#pragma once

#include <cstddef>
#include <memory>
#include <string>

#include "box_core/keep_awake.hpp"
#include "box_core/ports.hpp"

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

// An accepted upload of one MP3: writes its body onto the SD card piece by
// piece as it arrives, never holding the file in memory whole. It touches
// only the SD card, not the Box Core, so it runs outside the core's lock and
// the box keeps playing meanwhile. While it lives, the box does not switch
// itself off.
class SdUpload {
public:
    // Pieces of this size move through memory.
    static constexpr std::size_t kPieceBytes = 8 * 1024;

    SdUpload(std::unique_ptr<SdFileWriter> writer, std::size_t size, KeepAwake keepAwake)
        : writer_(std::move(writer)), size_(size), keepAwake_(std::move(keepAwake)) {}

    // Reads the announced size from body. Ok once the file is complete on
    // the SD card; Failed if the body broke off, was shorter or longer, or
    // the SD card could not write it, and then no file is left behind.
    SdOutcome receive(ByteSource& body);

private:
    std::unique_ptr<SdFileWriter> writer_;
    std::size_t size_;
    KeepAwake keepAwake_;
};

// Outcome of starting an upload: the upload to receive the body, if Ok.
struct SdUploadStart {
    SdOutcome outcome;
    std::unique_ptr<SdUpload> upload;
};

}  // namespace sanja
