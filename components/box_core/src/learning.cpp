#include "learning.hpp"

#include <optional>
#include <string>

namespace sanja {

namespace {
constexpr std::uint32_t kLearningMs = 5 * 60 * 1000;  // a forgotten "Card hinzufügen" ends
}  // namespace

void Learning::start(std::uint32_t nowMs) {
    status_ = LearningStatus{LearningState::Waiting, CardUid{}, std::nullopt};
    sinceMs_ = nowMs;
}

bool Learning::cardPlaced(const CardUid& uid, const Card* known) {
    if (!isRunning()) return false;
    status_.state = LearningState::Placed;
    status_.uid = uid;
    status_.knownName = known ? std::optional<std::string>(known->name) : std::nullopt;
    return true;
}

void Learning::cardSaved(const CardUid& uid) {
    if (status_.state == LearningState::Placed && status_.uid == uid) stop();
}

void Learning::tick(std::uint32_t nowMs) {
    if (isRunning() && nowMs - sinceMs_ >= kLearningMs) stop();
}

}  // namespace sanja
