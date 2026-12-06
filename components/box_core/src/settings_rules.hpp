#pragma once

#include "box_core/settings.hpp"

namespace sanja {

// What Settings a Parent may save: every value within its range, and a start
// volume no louder than either limit.
bool isValid(const Settings& settings);

bool operator==(const Settings& a, const Settings& b);
inline bool operator!=(const Settings& a, const Settings& b) { return !(a == b); }

}  // namespace sanja
