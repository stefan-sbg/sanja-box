#pragma once

#include <cstdint>

#include <esp_err.h>

#include "box_core/events.hpp"
#include "port_expander.hpp"

// Turns the Prev / Play-Pause / Next buttons on the port expander into
// ButtonPressed and ButtonReleased events (releases let the core time
// buttons held together), and the encoder's push button into EncoderPressed /
// EncoderReleased (the core tells a tap from a long press). A task polls the
// expander every few milliseconds
// and debounces; the expander's INT line (GPIO 36) is not used, because the
// ESP32 errata make edges on it unreliable once the ADC or Wi-Fi run.
class Buttons {
public:
    using EventSink = void (*)(const sanja::Event& event);

    esp_err_t start(PortExpander& expander, EventSink sink);

private:
    static void taskEntry(void* arg);
    void run();
    void sample(std::uint16_t levels);

    PortExpander* expander_ = nullptr;
    EventSink sink_ = nullptr;
    std::uint16_t pressed_ = 0;     // debounced, bit set = pressed
    std::uint16_t candidate_ = 0;   // last raw sample, bit set = pressed
    std::uint8_t stableSamples_ = 0;
    bool baselineTaken_ = false;
};
