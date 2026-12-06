#pragma once

#include "box_core/ports.hpp"
#include "led_ring.hpp"
#include "port_expander.hpp"

// The Power port: switches the peripherals off through the port expander and
// puts the ESP32 into deep sleep. Any change on the expander's inputs pulls
// its INT line (GPIO 36) low and wakes the ESP32; at boot,
// sleepAgainUnlessEncoderWoke() sends it straight back to sleep unless the
// encoder button is pressed. Waking boots the box afresh.
class PowerSwitch : public sanja::Power {
public:
    PowerSwitch(PortExpander& expander, LedRing& ledRing) : expander_(expander), ledRing_(ledRing) {}

    // Does not return.
    void powerOff() override;

    // Call first thing at boot, after the expander is initialised and before
    // the peripherals are powered.
    static void sleepAgainUnlessEncoderWoke(PortExpander& expander);

private:
    [[noreturn]] static void sleep(PortExpander& expander);

    PortExpander& expander_;
    LedRing& ledRing_;
};
