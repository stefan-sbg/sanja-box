# HTTP API: the JSON adapter between the web server and the Box Core.
# Built as an ESP-IDF component for the firmware and as a plain static
# library for the host contract tests (test/host). It must not depend on
# ESP-IDF; on the host, the including project provides a `cjson` target.
set(HTTP_API_SOURCES
    src/http_api.cpp
)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${HTTP_API_SOURCES} INCLUDE_DIRS include REQUIRES box_core PRIV_REQUIRES json)
else()
    add_library(http_api STATIC ${HTTP_API_SOURCES})
    target_include_directories(http_api PUBLIC include)
    target_link_libraries(http_api PUBLIC box_core PRIVATE cjson)
    target_compile_features(http_api PUBLIC cxx_std_17)
    target_compile_options(http_api PRIVATE -Wall -Wextra -Werror)
endif()
