#include "battery_monitor.hpp"

#include <iterator>

namespace sanja {

namespace {

struct CurvePoint {
    std::uint16_t millivolts;
    std::uint8_t percent;
};

// Resting voltage of a LiFePO4 cell against its charge, linear in between.
// The curve is flat between 20 and 90 %; calibrate on the real cell.
constexpr CurvePoint kCurve[] = {
    {2800, 0},  {2900, 4},  {3000, 8},  {3100, 12}, {3200, 20}, {3220, 30},
    {3250, 40}, {3270, 50}, {3300, 70}, {3320, 90}, {3350, 95}, {3400, 100},
};

// The hardware supervisor cuts off at about 2.75 V; these leave margin for
// the sag under load.
constexpr std::uint16_t kLowMv = 3050;
constexpr std::uint16_t kCriticalMv = 2900;
// A low battery ends only once the cell is charged well above low.
constexpr std::uint16_t kChargedMv = 3200;
constexpr int kMeasurementsToConfirm = 3;

std::uint8_t percentAt(std::uint16_t millivolts) {
    if (millivolts <= kCurve[0].millivolts) return kCurve[0].percent;
    for (std::size_t i = 1; i < std::size(kCurve); ++i) {
        const CurvePoint& lo = kCurve[i - 1];
        const CurvePoint& hi = kCurve[i];
        if (millivolts <= hi.millivolts) {
            return static_cast<std::uint8_t>(lo.percent + (millivolts - lo.millivolts) * (hi.percent - lo.percent) /
                                                              (hi.millivolts - lo.millivolts));
        }
    }
    return 100;
}

}  // namespace

void BatteryMonitor::measured(std::uint16_t millivolts) {
    millivolts_ = millivolts;
    lowInARow_ = millivolts <= kLowMv ? lowInARow_ + 1 : 0;
    criticalInARow_ = millivolts <= kCriticalMv ? criticalInARow_ + 1 : 0;
    if (criticalInARow_ >= kMeasurementsToConfirm) {
        charge_ = Charge::Critical;
    } else if (lowInARow_ >= kMeasurementsToConfirm) {
        charge_ = Charge::Low;
    } else if (millivolts >= kChargedMv) {
        charge_ = Charge::Ok;
    }
}

std::optional<std::uint8_t> BatteryMonitor::percent() const {
    if (!millivolts_) return std::nullopt;
    return percentAt(*millivolts_);
}

}  // namespace sanja
