#pragma once

#include <cstdint>

#include "box_core/card.hpp"

namespace sanja {

// Learning ("Card hinzufügen"): teaching the box a new Card. While it runs,
// the next Card placed is held for the Parent to assign and does not play.
// It ends when that Card is saved, when the Parent stops it, or after
// 5 minutes.
class Learning {
public:
    void start(std::uint32_t nowMs);
    void stop() { status_ = {}; }
    // A Card was placed: true if Learning holds it (then it must not play).
    // known is the Card if the box knows it already.
    bool cardPlaced(const CardUid& uid, const Card* known);
    // A Card was saved: if it is the one held, Learning is done.
    void cardSaved(const CardUid& uid);
    void tick(std::uint32_t nowMs);

    bool isRunning() const { return status_.state != LearningState::Off; }
    const LearningStatus& status() const { return status_; }

private:
    LearningStatus status_;
    std::uint32_t sinceMs_ = 0;
};

}  // namespace sanja
