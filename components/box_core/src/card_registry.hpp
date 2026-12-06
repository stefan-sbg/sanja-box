#pragma once

#include <vector>

#include "box_core/card.hpp"

namespace sanja {

// Card Registry: maps a Card's UID to the known Card and its Content.
// Seeded in memory for now; later backed by the Storage port.
class CardRegistry {
public:
    explicit CardRegistry(std::vector<Card> cards) : cards_(std::move(cards)) {}

    // The known Card with this UID, or nullptr if the box does not know it.
    const Card* find(const CardUid& uid) const;

private:
    std::vector<Card> cards_;
};

}  // namespace sanja
