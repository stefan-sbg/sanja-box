#include "headphone_jack.hpp"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board.hpp"

namespace {
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(50);
constexpr int kStableReads = 3;  // a change must last 150 ms (plug bounce)
}  // namespace

esp_err_t HeadphoneJack::init() {
    bool high = true;
    const esp_err_t err = expander_.readInput(board::kChannelHeadphoneDetect, high);
    plugged_ = err == ESP_OK && !high;
    return err;
}

esp_err_t HeadphoneJack::start(EventSink sink) {
    sink_ = sink;
    return xTaskCreate(&HeadphoneJack::taskEntry, "headphone_jack", 3072, this, 4, nullptr) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

void HeadphoneJack::taskEntry(void* arg) { static_cast<HeadphoneJack*>(arg)->run(); }

bool HeadphoneJack::read(bool& plugged) {
    bool high = true;
    if (expander_.readInput(board::kChannelHeadphoneDetect, high) != ESP_OK) return false;
    plugged = !high;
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
