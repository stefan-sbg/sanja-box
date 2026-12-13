#pragma once

#include <cstdint>
#include <optional>

namespace sanja {

// Battery Monitor: judges the LiFePO4 cell (Eremit IFR 32700) from its
// measured voltage: the charge left in per cent and whether it is low or
// critical. A low or critical voltage counts only when three measurements
// in a row show it, so a sag under the speaker's load is not mistaken for
// an empty cell.
class BatteryMonitor {
public:
    enum class Charge { Ok, Low, Critical };

    void measured(std::uint16_t millivolts);

    // Low stays until the cell is charged; critical means power off now.
    Charge charge() const { return charge_; }

    // The charge left, 0..100, from the last measurement; empty before one.
    std::optional<std::uint8_t> percent() const;

private:
    std::optional<std::uint16_t> millivolts_;
    Charge charge_ = Charge::Ok;
    int lowInARow_ = 0;
    int criticalInARow_ = 0;
};

}  // namespace sanja
