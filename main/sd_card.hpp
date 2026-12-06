#pragma once

#include <string>
#include <vector>

#include <esp_err.h>
#include <sd_protocol_types.h>

#include "box_core/ports.hpp"

// The SD card: FAT32 over SDMMC 1-bit, mounted at board::kSdMountPoint.
// Lists and changes folders and files for the Box Core; the Audio Player
// reads the files.
class SdCard : public sanja::SdFiles {
public:
    // The SD is on the switched peripheral rail: power it on first.
    esp_err_t mount();

    std::vector<sanja::SdEntry> list(const std::string& folderPath) override;
    bool makeFolder(const std::string& folderPath) override;
    // Writes to a hidden ".<name>.part" file next to the target and renames
    // it into place on finish(), so a broken upload never looks like a track.
    std::unique_ptr<sanja::SdFileWriter> createFile(const std::string& filePath) override;
    std::uint64_t freeBytes() override;
    bool remove(const std::string& path) override;

private:
    sdmmc_card_t* card_ = nullptr;
};
