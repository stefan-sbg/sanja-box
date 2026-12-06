#include "web_app/web_app.hpp"

namespace web_app {

// Generated table (web_app_files.cpp in the build directory).
extern const File kFiles[];
extern const std::size_t kFileCount;

const File* find(std::string_view path) {
    for (std::size_t i = 0; i < kFileCount; ++i) {
        if (path == kFiles[i].path) return &kFiles[i];
    }
    return nullptr;
}

}  // namespace web_app
