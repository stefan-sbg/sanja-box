#pragma once

#include <esp_err.h>
#include <rc522.h>

#include "box_core/events.hpp"

// RC522 reader over SPI. Turns place and remove into Box Core events.
// The reader never writes to a Card.
class CardReader {
public:
    using EventSink = void (*)(const sanja::Event& event);

    esp_err_t start(EventSink sink);

private:
    static void onPiccStateChanged(void* arg, esp_event_base_t base, int32_t id, void* data);

    EventSink sink_ = nullptr;
    rc522_driver_handle_t driver_ = nullptr;
    rc522_handle_t scanner_ = nullptr;
};
