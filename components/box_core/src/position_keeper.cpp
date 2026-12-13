#include "position_keeper.hpp"

namespace sanja {

namespace {
// At most this much playback is lost when the power goes while playing.
constexpr std::uint32_t kSaveEveryMs = 30000;
}  // namespace

Position PositionKeeper::recall(const CardUid& card) {
    card_ = card;
    saved_ = storage_.loadPosition(card);
    return saved_.value_or(Position{});
}

void PositionKeeper::playing(const Position& position) {
    const bool due = !saved_ || saved_->trackIndex != position.trackIndex ||
                     position.offsetMs < saved_->offsetMs || position.offsetMs - saved_->offsetMs >= kSaveEveryMs;
    if (due) keep(position);
}

void PositionKeeper::keep(const Position& position) {
    if (saved_ == position) return;
    storage_.savePosition(card_, position);
    saved_ = position;
}

void PositionKeeper::forget() {
    if (!saved_) return;
    storage_.erasePosition(card_);
    saved_.reset();
}

}  // namespace sanja
