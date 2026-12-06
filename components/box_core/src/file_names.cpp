#include "file_names.hpp"

#include <algorithm>

namespace sanja {

namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool isDigit(char c) { return c >= '0' && c <= '9'; }

}  // namespace

bool endsWithMp3(const std::string& name) {
    static const std::string kExtension = ".mp3";
    if (name.size() <= kExtension.size()) return false;
    return std::equal(kExtension.begin(), kExtension.end(), name.end() - kExtension.size(),
                      [](char ext, char c) { return ext == lower(c); });
}

bool fileNameLess(const std::string& a, const std::string& b) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (isDigit(a[i]) && isDigit(b[j])) {
            while (i < a.size() && a[i] == '0') ++i;
            while (j < b.size() && b[j] == '0') ++j;
            std::size_t endA = i;
            std::size_t endB = j;
            while (endA < a.size() && isDigit(a[endA])) ++endA;
            while (endB < b.size() && isDigit(b[endB])) ++endB;
            const std::size_t lengthA = endA - i;
            const std::size_t lengthB = endB - j;
            if (lengthA != lengthB) return lengthA < lengthB;
            const int cmp = a.compare(i, lengthA, b, j, lengthB);
            if (cmp != 0) return cmp < 0;
            i = endA;
            j = endB;
            continue;
        }
        const char ca = lower(a[i]);
        const char cb = lower(b[j]);
        if (ca != cb) return static_cast<unsigned char>(ca) < static_cast<unsigned char>(cb);
        ++i;
        ++j;
    }
    if (i < a.size() || j < b.size()) return j < b.size();
    return a < b;
}

bool isTrack(const SdEntry& entry) {
    return !entry.isFolder && !entry.name.empty() && entry.name.front() != '.' && endsWithMp3(entry.name);
}

bool sameName(const std::string& a, const std::string& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

bool isVisible(const SdEntry& entry) {
    if (entry.name.empty() || entry.name.front() == '.') return false;
    return !(entry.isFolder && entry.name == "System Volume Information");
}

bool isValidName(const std::string& name, std::size_t maxBytes) {
    if (name.empty() || name.size() > maxBytes) return false;
    if (name.front() == '.' || name.back() == '.' || name.back() == ' ') return false;
    if (name == "System Volume Information") return false;
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7f) return false;
        if (std::string("/\\:*?\"<>|").find(c) != std::string::npos) return false;
    }
    return true;
}

}  // namespace sanja
