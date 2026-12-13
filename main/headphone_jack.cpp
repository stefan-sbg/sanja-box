#include "headphone_jack.hpp"

#include <cstdint>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board.hpp"

namespace {
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(50);
constexpr int kStableReads = 3;  // a change must last 150 ms (plug bounce)
}  // namespace

esp_err_t HeadphoneJack::init() {
    bool plugged = false;
    if (!read(plugged)) return ESP_FAIL;
    plugged_ = plugged;
    return ESP_OK;
}

esp_err_t HeadphoneJack::start(EventSink sink) {
    sink_ = sink;
    return xTaskCreate(&HeadphoneJack::taskEntry, "headphone_jack", 3072, this, 4, nullptr) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

void HeadphoneJack::taskEntry(void* arg) { static_cast<HeadphoneJack*>(arg)->run(); }

bool HeadphoneJack::read(bool& plugged) {
    std::uint16_t levels = 0;
    if (expander_.readInputs(levels) != ESP_OK) return false;
    plugged = (levels & (1u << (board::kChannelHeadphoneDetect - 100))) == 0;  // active low
    return true;
}

void HeadphoneJack::run() {
    int differingReads = 0;
    for (;;) {
        vTaskDelay(kPollPeriod);
        bool plugged = plugged_;
        if (!read(plugged) || plugged == plugged_) {
            differingReads = 0;
            continue;
        }
        if (++differingReads < kStableReads) continue;
        differingReads = 0;
        plugged_ = plugged;
        if (plugged) {
            sink_(sanja::HeadphonesPlugged{});
        } else {
            sink_(sanja::HeadphonesUnplugged{});
        }
    }
}
