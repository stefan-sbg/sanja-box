#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// The Web App's files, embedded in the app image (see CMakeLists.txt).
namespace web_app {

struct File {
    const char* path;           // URL path, e.g. "/index.html"
    const std::uint8_t* gzip;   // the file's content, gzipped
    std::size_t size;           // bytes of gzip
};

// The file served at this URL path, or nullptr if the Web App has none.
const File* find(std::string_view path);

}  // namespace web_app
