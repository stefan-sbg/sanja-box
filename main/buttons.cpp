#include "buttons.hpp"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board.hpp"

namespace {

constexpr const char* kTag = "buttons";
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(10);
constexpr std::uint8_t kStableSamplesForChange = 3;  // ~30 ms debounce
constexpr std::uint32_t kTaskStackBytes = 3 * 1024;
constexpr UBaseType_t kTaskPriority = 4;

constexpr std::uint16_t bitOf(int channel) { return static_cast<std::uint16_t>(1u << (channel - 100)); }

struct Mapping {
    std::uint16_t bit;
    sanja::Button button;
};
constexpr Mapping kButtons[] = {
    {bitOf(board::kChannelPrevButton), sanja::Button::Prev},
    {bitOf(board::kChannelPlayPauseButton), sanja::Button::PlayPause},
    {bitOf(board::kChannelNextButton), sanja::Button::Next},
};
constexpr std::uint16_t kEncoderButton = bitOf(board::kChannelEncoderButton);
constexpr std::uint16_t kButtonMask = bitOf(board::kChannelPrevButton) | bitOf(board::kChannelPlayPauseButton) |
                                      bitOf(board::kChannelNextButton) | kEncoderButton;

}  // namespace

esp_err_t Buttons::start(PortExpander& expander, EventSink sink) {
    expander_ = &expander;
    sink_ = sink;
    if (xTaskCreate(&Buttons::taskEntry, "buttons", kTaskStackBytes, this, kTaskPriority, nullptr) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void Buttons::taskEntry(void* arg) { static_cast<Buttons*>(arg)->run(); }

void Buttons::run() {
    TickType_t lastWake = xTaskGetTickCount();
    for (;;) {
        std::uint16_t levels = 0;
        if (expander_->readInputs(levels) == ESP_OK) {
            sample(levels);
        } else {
            ESP_LOGW(kTag, "cannot read the port expander");
        }
        vTaskDelayUntil(&lastWake, kPollPeriod);
    }
}

void Buttons::sample(std::uint16_t levels) {
    const std::uint16_t raw = static_cast<std::uint16_t>(~levels) & kButtonMask;  // active low
    if (!baselineTaken_) {
        // A button held at boot is not a press. Its release still goes to
        // the core, which ignores a release without a press (e.g. the
        // encoder button that woke the box).
        pressed_ = candidate_ = raw;
        baselineTaken_ = true;
        return;
    }
    if (raw != candidate_) {
        candidate_ = raw;
        stableSamples_ = 1;
        return;
    }
    if (stableSamples_ < kStableSamplesForChange) ++stableSamples_;
    if (stableSamples_ < kStableSamplesForChange || raw == pressed_) return;

    const std::uint16_t newlyPressed = raw & static_cast<std::uint16_t>(~pressed_);
    const std::uint16_t newlyReleased = pressed_ & static_cast<std::uint16_t>(~raw);
    pressed_ = raw;
    for (const auto& mapping : kButtons) {
        if (newlyReleased & mapping.bit) sink_(sanja::ButtonReleased{mapping.button});
    }
    for (const auto& mapping : kButtons) {
        if (newlyPressed & mapping.bit) sink_(sanja::ButtonPressed{mapping.button});
    }
    if (newlyPressed & kEncoderButton) sink_(sanja::EncoderPressed{});
    if (newlyReleased & kEncoderButton) sink_(sanja::EncoderReleased{});
}
