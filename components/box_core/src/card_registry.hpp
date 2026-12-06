#pragma once

#include <vector>

#include "box_core/card.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// Card Registry: maps a Card's UID to the known Card and its Content. The
// Cards are kept through the Storage port; every change is saved at once.
class CardRegistry {
public:
    // The box keeps at most this many Cards.
    static constexpr std::size_t kMaxCards = 100;

    // Loads the stored Cards. extraCards are added as if stored (tests).
    CardRegistry(Storage& storage, std::vector<Card> extraCards);

    // The known Card with this UID, or nullptr if the box does not know it.
    const Card* find(const CardUid& uid) const;
    const std::vector<Card>& all() const { return cards_; }

    // Adds the Card, or changes the known Card with its UID.
    CardChange save(const Card& card);
    // Forgets the Card; false if it was not known.
    bool remove(const CardUid& uid);
    // Saves all these Cards at once, keeping other known Cards; nothing is
    // changed unless all are valid and fit.
    CardChange import(const std::vector<Card>& cards);

    static bool isValid(const Card& card);

private:
    Card* findMutable(const CardUid& uid);

    Storage& storage_;
    std::vector<Card> cards_;
};

}  // namespace sanja
