#include "card_registry.hpp"

#include <algorithm>

namespace sanja {

const Card* CardRegistry::find(const CardUid& uid) const {
    const auto it = std::find_if(cards_.begin(), cards_.end(), [&](const Card& card) { return card.uid == uid; });
    return it == cards_.end() ? nullptr : &*it;
}

}  // namespace sanja
