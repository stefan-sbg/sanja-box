#pragma once

#include <cstdint>
#include <optional>

#include "box_core/card.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// Position Keeper: remembers the Position of the Card that plays, through
// the Storage port. It decides when a Position is worth a flash write: on
// demand (removal, Card switch), when a new track starts and every 30 s of
// playback, and never twice for the same Position.
class PositionKeeper {
public:
    explicit PositionKeeper(Storage& storage) : storage_(storage) {}

    // Where this Card's Content should start: its saved Position or the
    // beginning. Makes it the Card whose Position is kept.
    Position recall(const CardUid& card);
    // The Card's Content plays at this Position; saved now and then.
    void playing(const Position& position);
    // Saves the Position now (unless it is saved already).
    void keep(const Position& position);
    // The Content ended: the Card starts from the beginning next time.
    void forget();

private:
    Storage& storage_;
    CardUid card_;
    std::optional<Position> saved_;  // what Storage holds for card_
};

}  // namespace sanja
