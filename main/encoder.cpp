#include "encoder.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

#include <esp_check.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>

#include "board.hpp"

namespace {
constexpr const char* kTag = "encoder";
constexpr int kCountLimit = 1000;  // the unit accumulates beyond it
constexpr int kCountsPerDetent = CONFIG_SANJA_ENCODER_COUNTS_PER_DETENT;
#ifdef CONFIG_SANJA_ENCODER_REVERSE
constexpr int kDirection = -1;
#else
constexpr int kDirection = 1;
#endif
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(20);
}  // namespace

esp_err_t Encoder::start(EventSink sink) {
    sink_ = sink;

    pcnt_unit_config_t unitConfig = {};
    unitConfig.low_limit = -kCountLimit;
    unitConfig.high_limit = kCountLimit;
    unitConfig.flags.accum_count = true;
    ESP_RETURN_ON_ERROR(pcnt_new_unit(&unitConfig, &unit_), kTag, "unit");

    pcnt_glitch_filter_config_t filterConfig = {};
    filterConfig.max_glitch_ns = 1000;
    ESP_RETURN_ON_ERROR(pcnt_unit_set_glitch_filter(unit_, &filterConfig), kTag, "glitch filter");

    // Both edges of both lines count (x4), as in ESP-IDF's rotary encoder example.
    pcnt_chan_config_t clkConfig = {};
    clkConfig.edge_gpio_num = board::kEncoderClk;
    clkConfig.level_gpio_num = board::kEncoderDt;
    pcnt_channel_handle_t clk = nullptr;
    ESP_RETURN_ON_ERROR(pcnt_new_channel(unit_, &clkConfig, &clk), kTag, "clk channel");
    pcnt_chan_config_t dtConfig = {};
    dtConfig.edge_gpio_num = board::kEncoderDt;
    dtConfig.level_gpio_num = board::kEncoderClk;
    pcnt_channel_handle_t dt = nullptr;
    ESP_RETURN_ON_ERROR(pcnt_new_channel(unit_, &dtConfig, &dt), kTag, "dt channel");

    ESP_RETURN_ON_ERROR(
        pcnt_channel_set_edge_action(clk, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE), kTag,
        "clk edge");
    ESP_RETURN_ON_ERROR(
        pcnt_channel_set_level_action(clk, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE), kTag,
        "clk level");
    ESP_RETURN_ON_ERROR(
        pcnt_channel_set_edge_action(dt, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE), kTag,
        "dt edge");
    ESP_RETURN_ON_ERROR(
        pcnt_channel_set_level_action(dt, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE), kTag,
        "dt level");

    // Watch points at the limits make the unit accumulate past them.
    ESP_RETURN_ON_ERROR(pcnt_unit_add_watch_point(unit_, -kCountLimit), kTag, "low watch point");
    ESP_RETURN_ON_ERROR(pcnt_unit_add_watch_point(unit_, kCountLimit), kTag, "high watch point");

    ESP_RETURN_ON_ERROR(pcnt_unit_enable(unit_), kTag, "enable");
    ESP_RETURN_ON_ERROR(pcnt_unit_clear_count(unit_), kTag, "clear");
    ESP_RETURN_ON_ERROR(pcnt_unit_start(unit_), kTag, "start");

    return xTaskCreate(&Encoder::taskEntry, "encoder", 3072, this, 4, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void Encoder::taskEntry(void* arg) { static_cast<Encoder*>(arg)->run(); }

void Encoder::run() {
    int consumed = 0;  // counts already turned into detents
    for (;;) {
        vTaskDelay(kPollPeriod);
        int count = 0;
        if (pcnt_unit_get_count(unit_, &count) != ESP_OK) continue;
        // Whole detents only; a half-turned detent waits for the next poll.
        const int detents = (count - consumed) / kCountsPerDetent;
        if (detents == 0) continue;
        consumed += detents * kCountsPerDetent;
        const int steps = std::clamp(detents * kDirection, int{std::numeric_limits<std::int16_t>::min()},
                                     int{std::numeric_limits<std::int16_t>::max()});
        sink_(sanja::EncoderTurned{static_cast<std::int16_t>(steps)});
    }
}
