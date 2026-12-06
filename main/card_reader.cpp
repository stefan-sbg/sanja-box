#include "card_reader.hpp"

#include <driver/rc522_spi.h>
#include <esp_check.h>
#include <esp_log.h>
#include <rc522_picc.h>

#include "board.hpp"

namespace {
constexpr const char* kTag = "card_reader";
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

    rc522_config_t scannerConfig = {};
    scannerConfig.driver = driver_;
    ESP_RETURN_ON_ERROR(rc522_create(&scannerConfig, &scanner_), kTag, "scanner");
    ESP_RETURN_ON_ERROR(
        rc522_register_events(scanner_, RC522_EVENT_PICC_STATE_CHANGED, &CardReader::onPiccStateChanged, this),
        kTag, "events");
    return rc522_start(scanner_);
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
