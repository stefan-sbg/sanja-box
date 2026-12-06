#pragma once

// Builds byte strings that look like ESP-IDF app images, as far as the
// firmware update checks them: the image header magic (0xE9) and the
// application description (magic 0xABCD5432, version, project name) right
// after the image and first segment headers. The rest is filler.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace sanja::fakes {

inline std::string firmwareImage(const std::string& project, const std::string& version, std::size_t size = 4096) {
    std::string image(size < 256 ? 256 : size, '\0');
    image[0] = static_cast<char>(0xE9);  // image header magic
    // esp_app_desc_t at offset 24 (image header) + 8 (segment header) = 32
    const std::uint8_t descMagic[] = {0x32, 0x54, 0xCD, 0xAB};  // 0xABCD5432, little endian
    std::memcpy(&image[32], descMagic, sizeof(descMagic));
    std::memcpy(&image[32 + 16], version.data(), version.size() < 31 ? version.size() : 31);
    std::memcpy(&image[32 + 48], project.data(), project.size() < 31 ? project.size() : 31);
    for (std::size_t i = 256; i < image.size(); ++i) image[i] = static_cast<char>(i * 7);
    image.resize(size);
    return image;
}

}  // namespace sanja::fakes
