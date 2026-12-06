#include "battery_gauge.hpp"

#include <esp_adc/adc_cali_scheme.h>
#include <esp_check.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>

#include "board.hpp"

namespace {
constexpr const char* kTag = "battery";
constexpr adc_unit_t kUnit = ADC_UNIT_1;
constexpr adc_channel_t kChannel = ADC_CHANNEL_7;  // board::kBatteryVoltage, GPIO 35
constexpr adc_atten_t kAttenuation = ADC_ATTEN_DB_12;
// The divider's source impedance is high (75 kOhm): average many samples.
constexpr int kSamples = 32;
constexpr TickType_t kMeasureEvery = pdMS_TO_TICKS(30 * 1000);
}  // namespace

esp_err_t BatteryGauge::init() {
    adc_oneshot_unit_init_cfg_t unitConfig = {};
    unitConfig.unit_id = kUnit;
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unitConfig, &adc_), kTag, "adc unit");

    adc_oneshot_chan_cfg_t channelConfig = {};
    channelConfig.atten = kAttenuation;
    channelConfig.bitwidth = ADC_BITWIDTH_DEFAULT;
    ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(adc_, kChannel, &channelConfig), kTag, "adc channel");

    // The classic ESP32 calibrates by line fitting from the eFuse values.
    adc_cali_line_fitting_config_t calibrationConfig = {};
    calibrationConfig.unit_id = kUnit;
    calibrationConfig.atten = kAttenuation;
    calibrationConfig.bitwidth = ADC_BITWIDTH_DEFAULT;
    return adc_cali_create_scheme_line_fitting(&calibrationConfig, &calibration_);
}

bool BatteryGauge::measure(std::uint16_t& millivolts) {
    if (adc_ == nullptr || calibration_ == nullptr) return false;
    int sum = 0;
    for (int i = 0; i < kSamples; ++i) {
        int raw = 0;
        int adcMv = 0;
        if (adc_oneshot_read(adc_, kChannel, &raw) != ESP_OK) return false;
        if (adc_cali_raw_to_voltage(calibration_, raw, &adcMv) != ESP_OK) return false;
        sum += adcMv;
    }
    const int batteryMv = sum / kSamples * board::kBatteryDividerRatio + CONFIG_SANJA_BATTERY_OFFSET_MV;
    millivolts = static_cast<std::uint16_t>(batteryMv < 0 ? 0 : batteryMv);
    ESP_LOGI(kTag, "battery: %u mV", static_cast<unsigned>(millivolts));
    return true;
}

esp_err_t BatteryGauge::start(EventSink sink) {
    sink_ = sink;
    return xTaskCreate(&BatteryGauge::taskEntry, "battery", 3072, this, 2, nullptr) == pdPASS ? ESP_OK
                                                                                              : ESP_ERR_NO_MEM;
}

void BatteryGauge::taskEntry(void* arg) { static_cast<BatteryGauge*>(arg)->run(); }

void BatteryGauge::run() {
    for (;;) {
        vTaskDelay(kMeasureEvery);
        std::uint16_t millivolts = 0;
        if (measure(millivolts)) sink_(sanja::BatteryMeasured{millivolts});
    }
}
