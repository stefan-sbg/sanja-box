#pragma once

#include <memory>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/events.hpp"
#include "box_core/ports.hpp"
#include "box_core/settings.hpp"

namespace sanja {

// The hardware-independent box: events go in through handle(), commands come
// out through the ports. All behaviour lives behind this facade.
class BoxCore {
public:
    struct Ports {
        LedPort& led;
        Clock& clock;
        SdFiles& sdFiles;
        Player& player;
        AudioOutput& audioOutput;
        Storage& storage;
        // Optional: without a Power port the box never switches itself off.
        Power* power = nullptr;
    };

    // knownCards seeds the Card Registry.
    BoxCore(Ports ports, std::vector<Card> knownCards, Settings settings = {});
    ~BoxCore();
    BoxCore(const BoxCore&) = delete;
    BoxCore& operator=(const BoxCore&) = delete;

    void handle(const Event& event);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sanja
