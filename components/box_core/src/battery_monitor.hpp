#pragma once

#include <cstdint>
#include <optional>

namespace sanja {

// Battery Monitor: judges the LiFePO4 cell (Eremit IFR 32700) from its
// measured voltage: the charge left in per cent and whether it is low or
// critical.
class BatteryMonitor {
public:
    void measured(std::uint16_t millivolts);

    // The charge left, 0..100, from the last measurement; empty before one.
    std::optional<std::uint8_t> percent() const;

private:
    std::optional<std::uint16_t> millivolts_;
};

}  // namespace sanja
