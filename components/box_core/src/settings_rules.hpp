#pragma once

#include "box_core/settings.hpp"

namespace sanja {

// What Settings a Parent may save: every value within its range, and a start
// volume no louder than either limit.
bool isValid(const Settings& settings);

// base with the values a Parent sets (volume, power, LED) taken from parent;
// the rest (e.g. the Spotify redirect URI) stays as in base.
Settings withParentSettings(Settings base, const Settings& parent);

// Compares the values a Parent sets.
bool operator==(const Settings& a, const Settings& b);
inline bool operator!=(const Settings& a, const Settings& b) { return !(a == b); }

}  // namespace sanja
