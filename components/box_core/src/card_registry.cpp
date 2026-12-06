#include "card_registry.hpp"

#include <algorithm>
#include <cctype>

namespace sanja {

namespace {

constexpr std::size_t kMaxNameLength = 64;   // bytes of UTF-8
constexpr std::size_t kMaxPathLength = 255;  // bytes, as FAT allows

bool isValidUid(const CardUid& uid) { return uid.length() == 4 || uid.length() == 7 || uid.length() == 10; }

// An absolute path below the SD root: "/Bobo" or "/Hörspiele/Bobo"; no
// empty, "." or ".." parts and no trailing slash.
bool isValidSdPath(const std::string& path) {
    if (path.size() < 2 || path.size() > kMaxPathLength || path.front() != '/' || path.back() == '/') return false;
    std::size_t start = 1;
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return false;
        start = end + 1;
    }
    return true;
}

constexpr std::size_t kSpotifyIdLength = 22;
constexpr std::size_t kMaxContextNameLength = 128;  // bytes of UTF-8

// "spotify:playlist:<id>", "spotify:album:<id>" or "spotify:show:<id>",
// with a base-62 id of 22 characters.
bool isValidSpotifyUri(const std::string& uri) {
    for (const char* prefix : {"spotify:playlist:", "spotify:album:", "spotify:show:"}) {
        const std::string type(prefix);
        if (uri.compare(0, type.size(), type) != 0) continue;
        const std::string id = uri.substr(type.size());
        return id.size() == kSpotifyIdLength &&
               std::all_of(id.begin(), id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)); });
    }
    return false;
}

bool isValidContent(const Content& content) {
    if (const auto* folder = std::get_if<SdFolder>(&content)) return isValidSdPath(folder->path);
    const auto& context = std::get<SpotifyContext>(content);
    return isValidSpotifyUri(context.uri) && context.name.size() <= kMaxContextNameLength;
}

}  // namespace

CardRegistry::CardRegistry(Storage& storage, std::vector<Card> extraCards)
    : storage_(storage), cards_(storage.loadCards()) {
    for (auto& card : extraCards) {
        if (Card* known = findMutable(card.uid)) {
            *known = std::move(card);
        } else {
            cards_.push_back(std::move(card));
        }
    }
}

bool CardRegistry::isValid(const Card& card) {
    return isValidUid(card.uid) && !card.name.empty() && card.name.size() <= kMaxNameLength &&
           isValidContent(card.content);
}

const Card* CardRegistry::find(const CardUid& uid) const {
    const auto it = std::find_if(cards_.begin(), cards_.end(), [&](const Card& card) { return card.uid == uid; });
    return it == cards_.end() ? nullptr : &*it;
}

Card* CardRegistry::findMutable(const CardUid& uid) { return const_cast<Card*>(find(uid)); }

CardChange CardRegistry::save(const Card& card) {
    if (!isValid(card)) return CardChange::Invalid;
    CardChange change = CardChange::Updated;
    if (Card* known = findMutable(card.uid)) {
        *known = card;
    } else {
        if (cards_.size() >= kMaxCards) return CardChange::Full;
        cards_.push_back(card);
        change = CardChange::Created;
    }
    storage_.saveCards(cards_);
    return change;
}

bool CardRegistry::remove(const CardUid& uid) {
    const auto it = std::find_if(cards_.begin(), cards_.end(), [&](const Card& card) { return card.uid == uid; });
    if (it == cards_.end()) return false;
    cards_.erase(it);
    storage_.saveCards(cards_);
    return true;
}

CardChange CardRegistry::import(const std::vector<Card>& cards) {
    std::vector<Card> merged = cards_;
    for (const Card& card : cards) {
        if (!isValid(card)) return CardChange::Invalid;
        const auto it =
            std::find_if(merged.begin(), merged.end(), [&](const Card& known) { return known.uid == card.uid; });
        if (it != merged.end()) {
            *it = card;
        } else {
            merged.push_back(card);
        }
    }
    if (merged.size() > kMaxCards) return CardChange::Full;
    cards_ = std::move(merged);
    storage_.saveCards(cards_);
    return CardChange::Updated;
}

}  // namespace sanja
