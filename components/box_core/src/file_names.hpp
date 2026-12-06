#pragma once

#include <cstddef>
#include <string>

#include "box_core/ports.hpp"

namespace sanja {

// Rules about names on the SD card, shared by Playback and SD Folder
// management.

// File-name order as file managers show it: case is ignored and runs of
// digits compare by value, so "2 x.mp3" comes before "10 x.mp3". Ties (names
// that differ only in case or leading zeros) fall back to byte order.
bool fileNameLess(const std::string& a, const std::string& b);

// Whether the name ends in ".mp3", in any case.
bool endsWithMp3(const std::string& name);

// A track is an MP3 file directly in the folder. Hidden files are skipped,
// including the "._name" files macOS leaves when copying to FAT.
bool isTrack(const SdEntry& entry);

// Whether a Parent sees this entry in the Web App: hidden entries (".name")
// and the folder Windows keeps on every drive are not shown.
bool isVisible(const SdEntry& entry);

// Whether a Parent may give a folder or file this name: 1 to maxBytes bytes
// of UTF-8, not hidden, no path separators or characters FAT does not allow,
// not ending in a space or dot (FAT would drop them).
bool isValidName(const std::string& name, std::size_t maxBytes);

// Whether two names or paths are the same on FAT, which ignores the case of
// ASCII letters.
bool sameName(const std::string& a, const std::string& b);

}  // namespace sanja
