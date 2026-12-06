#pragma once

#include <cstdint>

#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_err.h>

#include "box_core/events.hpp"

// Measures the battery cell's voltage on GPIO 35 (ADC1, 300k/100k divider)
// and posts BatteryMeasured now and then. It only measures: what the
// voltage means (per cent, low, critical) is the Box Core's business.
// With USB plugged in the charger lifts the voltage, so the box reads full.
class BatteryGauge {
public:
    using EventSink = void (*)(const sanja::Event& event);

    esp_err_t init();
    // One measurement (averaged over several samples) in millivolts.
    bool measure(std::uint16_t& millivolts);
    // Measures every 30 s in a task and posts the result.
    esp_err_t start(EventSink sink);

private:
    static void taskEntry(void* arg);
    void run();

    EventSink sink_ = nullptr;
    adc_oneshot_unit_handle_t adc_ = nullptr;
    adc_cali_handle_t calibration_ = nullptr;
};
