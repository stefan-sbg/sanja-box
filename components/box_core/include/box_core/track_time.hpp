#pragma once

#include <algorithm>
#include <cstdint>

namespace sanja {

// How far a Track has played and how long it is.
struct TrackTime {
    std::uint32_t elapsedMs = 0;
    std::uint32_t durationMs = 0;  // 0 while unknown

    // How far the Track has played, 0..1000; 0 while its length is unknown.
    std::uint16_t perMille() const {
        if (durationMs == 0) return 0;
        // 64 bits: audiobook tracks can be longer than 4.3 million ms / 1000.
        const std::uint64_t perMille = std::uint64_t{elapsedMs} * 1000 / durationMs;
        return static_cast<std::uint16_t>(std::min<std::uint64_t>(perMille, 1000));
    }
};

}  // namespace sanja
