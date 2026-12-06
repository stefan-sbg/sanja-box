#pragma once

#include <vector>

#include "box_core/card.hpp"

// Hard-coded known Cards until Cards can be learned in the Web App.
// To add a Card: place it, copy the UID from the serial log
// ("Card placed: 04 A1 B2 ..."), and add an entry below.
inline std::vector<sanja::Card> seedCards() {
    using namespace sanja;
    return {
        Card{CardUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80}, "Beispiel-Card", SdFolder{"/beispiel"}},
    };
}
