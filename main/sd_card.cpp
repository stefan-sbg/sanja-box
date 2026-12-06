#include "sd_card.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>

#include <driver/sdmmc_host.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

#include "board.hpp"

namespace {

constexpr const char* kTag = "sd_card";

std::string onCard(const std::string& path) { return std::string(board::kSdMountPoint) + path; }

// Deletes a file, or a folder after everything in it.
bool removeOnCard(const std::string& path) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0) return false;
    if (!S_ISDIR(info.st_mode)) return unlink(path.c_str()) == 0;
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) return false;
    bool ok = true;
    std::vector<std::string> names;
    while (const dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..") names.push_back(name);
    }
    closedir(dir);
    for (const auto& name : names) ok = removeOnCard(path + "/" + name) && ok;
    return rmdir(path.c_str()) == 0 && ok;
}

class PartFileWriter : public sanja::SdFileWriter {
public:
    PartFileWriter(std::string partPath, std::string finalPath, FILE* file)
        : partPath_(std::move(partPath)), finalPath_(std::move(finalPath)), file_(file) {}
    ~PartFileWriter() override {
        if (file_ != nullptr) std::fclose(file_);
        if (!finished_) unlink(partPath_.c_str());
    }
    bool write(const char* data, std::size_t size) override {
        return file_ != nullptr && std::fwrite(data, 1, size, file_) == size;
    }
    bool finish() override {
        if (file_ == nullptr) return false;
        const bool closed = std::fclose(file_) == 0;
        file_ = nullptr;
        if (!closed || rename(partPath_.c_str(), finalPath_.c_str()) != 0) {
            ESP_LOGE(kTag, "cannot store %s", finalPath_.c_str());
            return false;
        }
        finished_ = true;
        return true;
    }

private:
    std::string partPath_;
    std::string finalPath_;
    FILE* file_;
    bool finished_ = false;
};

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
    const std::string path = onCard(folderPath);
    if (mkdir(path.c_str(), 0775) != 0) {
        ESP_LOGE(kTag, "cannot create %s", path.c_str());
        return false;
    }
    return true;
}

std::unique_ptr<sanja::SdFileWriter> SdCard::createFile(const std::string& filePath) {
    const std::size_t slash = filePath.rfind('/');
    const std::string finalPath = onCard(filePath);
    const std::string partPath = onCard(filePath.substr(0, slash + 1) + "." + filePath.substr(slash + 1) + ".part");
    unlink(partPath.c_str());  // left over from an upload cut off by a power loss
    FILE* file = std::fopen(partPath.c_str(), "wb");
    if (file == nullptr) {
        ESP_LOGE(kTag, "cannot create %s", partPath.c_str());
        return nullptr;
    }
    return std::make_unique<PartFileWriter>(partPath, finalPath, file);
}

std::uint64_t SdCard::freeBytes() {
    if (card_ == nullptr) return 0;
    std::uint64_t total = 0;
    std::uint64_t free = 0;
    if (esp_vfs_fat_info(board::kSdMountPoint, &total, &free) != ESP_OK) return 0;
    return free;
}

bool SdCard::remove(const std::string& path) {
    if (!removeOnCard(onCard(path))) {
        ESP_LOGE(kTag, "cannot delete %s", path.c_str());
        return false;
    }
    return true;
}
