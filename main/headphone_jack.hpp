#pragma once

#include <esp_err.h>

#include "box_core/events.hpp"
#include "port_expander.hpp"

// Headphone detection on the port expander. init() reads the state at boot;
// start() polls it and posts HeadphonesPlugged / HeadphonesUnplugged when it
// changes (debounced).
class HeadphoneJack {
public:
    using EventSink = void (*)(const sanja::Event& event);

    explicit HeadphoneJack(PortExpander& expander) : expander_(expander) {}

    esp_err_t init();
    bool plugged() const { return plugged_; }
    esp_err_t start(EventSink sink);

private:
    static void taskEntry(void* arg);
    void run();
    bool read(bool& plugged);

    PortExpander& expander_;
    EventSink sink_ = nullptr;
    bool plugged_ = false;  // last reported state
};
