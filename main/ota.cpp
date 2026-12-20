#include "ota.hpp"

#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {

constexpr const char* kTag = "ota";
// Long enough for the answer to the upload to reach the phone.
constexpr TickType_t kRestartDelay = pdMS_TO_TICKS(1500);
// beforeRestart writes the Position to NVS.
constexpr std::uint32_t kRestartTaskStack = 4096;

}  // namespace

std::size_t OtaSlot::capacity() const {
    const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
    return next != nullptr ? next->size : 0;
}

bool OtaSlot::begin(std::size_t imageSize) {
    partition_ = esp_ota_get_next_update_partition(nullptr);
    if (partition_ == nullptr) return false;
    // Sequential writes erase sector by sector as the image arrives, instead
    // of erasing the whole slot up front while the upload stalls.
    const esp_err_t err = esp_ota_begin(partition_, OTA_WITH_SEQUENTIAL_WRITES, &handle_);
    if (err != ESP_OK) {
        // e.g. ESP_ERR_OTA_ROLLBACK_INVALID_STATE while this image is not yet confirmed
        ESP_LOGE(kTag, "cannot start the update: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(kTag, "writing %u bytes to %s", static_cast<unsigned>(imageSize), partition_->label);
    return true;
}

bool OtaSlot::write(const std::uint8_t* data, std::size_t size) {
    const esp_err_t err = esp_ota_write(handle_, data, size);
    if (err != ESP_OK) ESP_LOGE(kTag, "write failed: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

bool OtaSlot::finish() {
    esp_err_t err = esp_ota_end(handle_);  // verifies segments, checksum and hash
    if (err == ESP_OK) err = esp_ota_set_boot_partition(partition_);
    if (err != ESP_OK) ESP_LOGE(kTag, "image rejected: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

void OtaSlot::abort() {
    esp_ota_abort(handle_);
    ESP_LOGW(kTag, "update abandoned");
}

void OtaSlot::restartSoon() {
    if (xTaskCreate(&OtaSlot::restart, "ota_restart", kRestartTaskStack, this, 5, nullptr) != pdPASS) {
        esp_restart();
    }
}

void OtaSlot::restart(void* self) {
    vTaskDelay(kRestartDelay);
    ESP_LOGI(kTag, "restarting into the new firmware");
    auto* slot = static_cast<OtaSlot*>(self);
    if (slot->beforeRestart_) slot->beforeRestart_();
    esp_restart();
}

OtaRunningImage::OtaRunningImage() {
    esp_ota_img_states_t state;
    pending_ = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
               state == ESP_OTA_IMG_PENDING_VERIFY;
    if (pending_) ESP_LOGI(kTag, "new firmware %s: waiting for its self-check", runningFirmwareVersion().c_str());
}

void OtaRunningImage::confirm() {
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        pending_ = false;
        ESP_LOGI(kTag, "new firmware confirmed");
    }
}

void OtaRunningImage::rollBack() {
    ESP_LOGE(kTag, "new firmware failed its self-check: rolling back");
    esp_ota_mark_app_invalid_rollback_and_reboot();
}

std::string runningFirmwareVersion() { return esp_app_get_description()->version; }
