#pragma once

#include <esp_timer.h>

#include <cstdint>

// Milliseconds since the box was switched on; wraps around after 49 days.
inline std::uint32_t nowMs() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }
