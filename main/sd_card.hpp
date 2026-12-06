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

private:
    sdmmc_card_t* card_ = nullptr;
};
