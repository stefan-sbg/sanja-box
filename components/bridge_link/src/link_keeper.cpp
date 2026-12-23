#include "bridge_link/link_keeper.hpp"

#include <algorithm>

namespace sanja {

namespace {
constexpr std::uint32_t kAfterLossMs = 1000;
constexpr std::uint32_t kAfterUnreachableMs = 5000;
// Rarely enough that the bridge has forgotten the last wrong code, so a
// Parent who then enters the right one need not wait.
constexpr std::uint32_t kAfterWrongCodeMs = 5 * 60 * 1000;
constexpr std::uint32_t kAfterIncompatibleMs = 60 * 1000;
constexpr std::uint32_t kShortestPauseMs = 1000;
constexpr std::uint32_t kLongestPauseMs = 60 * 1000;
}  // namespace

void LinkKeeper::start(std::uint32_t nowMs) {
    status_ = BridgeConnection::Connecting;
    connected_ = false;
    dueMs_ = nowMs;
}

bool LinkKeeper::isDue(std::uint32_t nowMs) const {
    // Signed, because the clock wraps around.
    return !connected_ && static_cast<std::int32_t>(nowMs - dueMs_) >= 0;
}

void LinkKeeper::connected(bool loggedIn, std::optional<int> soloistDaysLeft) {
    soloistDaysLeft_ = soloistDaysLeft;
    connected_ = true;
    status_ = loggedIn ? BridgeConnection::Ready : BridgeConnection::NotLoggedIn;
}

void LinkKeeper::ended(LinkEnd end, std::uint32_t retryAfterMs, std::uint32_t nowMs) {
    std::uint32_t pauseMs = kAfterUnreachableMs;
    switch (end) {
        case LinkEnd::Lost:
        case LinkEnd::NotFound:
            if (connected_) pauseMs = kAfterLossMs;
            status_ = connected_ ? BridgeConnection::Connecting : BridgeConnection::Unreachable;
            break;
        case LinkEnd::WrongCode:
            status_ = BridgeConnection::WrongCode;
            pauseMs = kAfterWrongCodeMs;
            break;
        case LinkEnd::Incompatible:
            status_ = BridgeConnection::Incompatible;
            pauseMs = kAfterIncompatibleMs;
            break;
        case LinkEnd::TooManyAttempts:
            // Whether this code is right is still open: the status stays.
            pauseMs = std::min(std::max(retryAfterMs, kShortestPauseMs), kLongestPauseMs);
            break;
    }
    connected_ = false;
    dueMs_ = nowMs + pauseMs;
}

}  // namespace sanja
