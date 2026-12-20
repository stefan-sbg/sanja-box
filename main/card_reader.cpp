#include "card_reader.hpp"

#include <driver/rc522_spi.h>
#include <esp_check.h>
#include <esp_log.h>
#include <rc522_pcd_internal.h>  // the public API cannot read registers or set the chip up again
#include <rc522_picc.h>

#include "board.hpp"

namespace {
constexpr const char* kTag = "card_reader";
constexpr TickType_t kCheckPeriod = pdMS_TO_TICKS(1000);
constexpr std::uint32_t kResetTimeoutMs = 150;
constexpr std::uint32_t kWatchTaskStack = 4096;
constexpr UBaseType_t kWatchTaskPriority = 2;

// Whether the RC522 still has what rc522_pcd_init() set: antenna on, 100 %
// ASK, automatic timer. All three are off after a reset of the chip.
bool isSetUp(rc522_handle_t scanner) {
    std::uint8_t txControl = 0, txAsk = 0, timerMode = 0;
    if (rc522_pcd_read(scanner, RC522_PCD_TX_CONTROL_REG, &txControl) != ESP_OK ||
        rc522_pcd_read(scanner, RC522_PCD_TX_ASK_REG, &txAsk) != ESP_OK ||
        rc522_pcd_read(scanner, RC522_PCD_TIMER_MODE_REG, &timerMode) != ESP_OK) {
        return false;
    }
    constexpr std::uint8_t kAntennaOn = RC522_PCD_TX1_RF_EN_BIT | RC522_PCD_TX2_RF_EN_BIT;
    return (txControl & kAntennaOn) == kAntennaOn && txAsk == RC522_PCD_FORCE_100_ASK_BIT &&
           timerMode == RC522_PCD_T_AUTO_BIT;
}
}  // namespace

esp_err_t CardReader::start(EventSink sink) {
    sink_ = sink;

    static spi_bus_config_t busConfig = {};
    busConfig.mosi_io_num = board::kRfidMosi;
    busConfig.miso_io_num = board::kRfidMiso;
    busConfig.sclk_io_num = board::kRfidSck;
    busConfig.quadwp_io_num = -1;
    busConfig.quadhd_io_num = -1;

    rc522_spi_config_t driverConfig = {};
    driverConfig.host_id = SPI3_HOST;
    driverConfig.bus_config = &busConfig;
    driverConfig.dev_config.spics_io_num = board::kRfidCs;
    driverConfig.rst_io_num = GPIO_NUM_NC;  // not wired on ESPuino Complete; soft reset

    ESP_RETURN_ON_ERROR(rc522_spi_create(&driverConfig, &driver_), kTag, "spi driver");
    ESP_RETURN_ON_ERROR(rc522_driver_install(driver_), kTag, "driver install");

    scannerMutex_ = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(scannerMutex_ != nullptr, ESP_ERR_NO_MEM, kTag, "mutex");

    rc522_config_t scannerConfig = {};
    scannerConfig.driver = driver_;
    scannerConfig.task_mutex = scannerMutex_;
    ESP_RETURN_ON_ERROR(rc522_create(&scannerConfig, &scanner_), kTag, "scanner");
    ESP_RETURN_ON_ERROR(
        rc522_register_events(scanner_, RC522_EVENT_PICC_STATE_CHANGED, &CardReader::onPiccStateChanged, this),
        kTag, "events");
    ESP_RETURN_ON_ERROR(rc522_start(scanner_), kTag, "start");

    // Without the watch task the reader still works, it just cannot recover.
    if (xTaskCreate(&CardReader::watchTask, "card_watch", kWatchTaskStack, this, kWatchTaskPriority, nullptr) != pdPASS) {
        ESP_LOGE(kTag, "watch task did not start");
    }
    return ESP_OK;
}

void CardReader::watchTask(void* arg) {
    auto* self = static_cast<CardReader*>(arg);
    for (;;) {
        vTaskDelay(kCheckPeriod);
        self->recoverIfReset();
    }
}

// A dip of the supply or a loose contact can reset the RC522 while the box
// runs on. The chip then still answers over SPI, but its antenna is off.
void CardReader::recoverIfReset() {
    // The scanner's task holds the mutex while it talks to the chip.
    xSemaphoreTake(scannerMutex_, portMAX_DELAY);
    if (isSetUp(scanner_)) {
        failing_ = false;
    } else {
        // Log a reader that stays broken once, not every second.
        if (!failing_) ESP_LOGW(kTag, "RC522 lost its setup, setting it up again");
        const bool recovered = rc522_pcd_reset(scanner_, kResetTimeoutMs) == ESP_OK &&
                               rc522_pcd_init(scanner_) == ESP_OK && isSetUp(scanner_);
        if (!recovered && !failing_) ESP_LOGE(kTag, "RC522 does not recover, trying on");
        failing_ = !recovered;
    }
    xSemaphoreGive(scannerMutex_);
}

void CardReader::onPiccStateChanged(void* arg, esp_event_base_t, int32_t, void* data) {
    auto* self = static_cast<CardReader*>(arg);
    const auto* event = static_cast<const rc522_picc_state_changed_event_t*>(data);
    const rc522_picc_t* picc = event->picc;

    if (picc->state == RC522_PICC_STATE_ACTIVE) {
        char uidText[RC522_PICC_UID_STR_BUFFER_SIZE_MAX];
        rc522_picc_uid_to_str(&picc->uid, uidText, sizeof(uidText));
        ESP_LOGI(kTag, "Card placed: %s", uidText);
        self->sink_(sanja::CardPlaced{sanja::CardUid{picc->uid.value, picc->uid.length}});
    } else if (picc->state == RC522_PICC_STATE_IDLE && event->old_state >= RC522_PICC_STATE_ACTIVE) {
        ESP_LOGI(kTag, "Card removed");
        self->sink_(sanja::CardRemoved{});
    }
}
