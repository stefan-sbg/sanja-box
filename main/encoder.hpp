#pragma once

#include <driver/pulse_cnt.h>
#include <esp_err.h>

#include "box_core/events.hpp"

// The rotary encoder's turns, counted by the PCNT peripheral in quadrature
// (with a glitch filter instead of GPIO interrupts, so the GPIO 36/39 errata
// does not matter). A task polls the count and posts EncoderTurned per
// detent. The encoder's push button is on the port expander, not here.
class Encoder {
public:
    using EventSink = void (*)(const sanja::Event& event);

    esp_err_t start(EventSink sink);

private:
    static void taskEntry(void* arg);
    void run();

    EventSink sink_ = nullptr;
    pcnt_unit_handle_t unit_ = nullptr;
};
