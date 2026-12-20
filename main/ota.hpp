#pragma once

#include <functional>
#include <string>

#include <esp_ota_ops.h>

#include "box_core/firmware_update.hpp"

// The firmware update's ports on the box, over ESP-IDF's OTA API
// (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE, two OTA slots in partitions.csv).

// The inactive OTA slot.
class OtaSlot : public sanja::FirmwareSlot {
public:
    // Runs just before the restart, e.g. to save the Position.
    explicit OtaSlot(std::function<void()> beforeRestart) : beforeRestart_(std::move(beforeRestart)) {}

    std::size_t capacity() const override;
    bool begin(std::size_t imageSize) override;
    bool write(const std::uint8_t* data, std::size_t size) override;
    bool finish() override;
    void abort() override;
    void restartSoon() override;

private:
    static void restart(void* self);

    std::function<void()> beforeRestart_;
    const esp_partition_t* partition_ = nullptr;
    esp_ota_handle_t handle_ = 0;
};

// The running image and its rollback state.
class OtaRunningImage : public sanja::RunningImage {
public:
    OtaRunningImage();

    bool awaitingConfirmation() const override { return pending_; }
    void confirm() override;
    void rollBack() override;

private:
    bool pending_ = false;
};

// The running firmware's version (version.txt at build time).
std::string runningFirmwareVersion();
