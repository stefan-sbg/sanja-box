#include "sd_card.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <driver/sdmmc_host.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

#include "board.hpp"

namespace {
constexpr const char* kTag = "sd_card";
}  // namespace

esp_err_t SdCard::mount() {
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();  // slot 1
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;    // 20 MHz; plenty for MP3

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;  // in addition to the board's pull-ups

    esp_vfs_fat_sdmmc_mount_config_t mountConfig = {};
    mountConfig.format_if_mount_failed = false;  // never wipe the Parent's files
    mountConfig.max_files = 4;
    mountConfig.allocation_unit_size = 16 * 1024;

    const esp_err_t err = esp_vfs_fat_sdmmc_mount(board::kSdMountPoint, &host, &slot, &mountConfig, &card_);
    if (err == ESP_OK) {
        sdmmc_card_print_info(stdout, card_);
    } else {
        ESP_LOGE(kTag, "mount failed: %s", esp_err_to_name(err));
    }
    return err;
}

std::vector<sanja::SdEntry> SdCard::list(const std::string& folderPath) {
    std::vector<sanja::SdEntry> entries;
    const std::string path = std::string(board::kSdMountPoint) + folderPath;
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) {
        ESP_LOGW(kTag, "no folder %s", path.c_str());
        return entries;
    }
    while (const dirent* entry = readdir(dir)) {
        entries.push_back(sanja::SdEntry{entry->d_name, entry->d_type == DT_DIR});
    }
    closedir(dir);
    return entries;
}

bool SdCard::makeFolder(const std::string& folderPath) {
    const std::string path = std::string(board::kSdMountPoint) + folderPath;
    if (mkdir(path.c_str(), 0775) != 0) {
        ESP_LOGE(kTag, "cannot create %s", path.c_str());
        return false;
    }
    return true;
}
