# The box's end of the link to the Spotify Bridge (docs/bridge-link.md),
# without sockets, tasks or mDNS: those are in main/bridge_receiver.cpp.
# Built as an ESP-IDF component for the firmware and as a plain static
# library for the host tests (test/host). It must not depend on ESP-IDF; on
# the host, the including project provides the `cjson` and `mbedcrypto_hmac`
# targets.
set(BRIDGE_LINK_SOURCES
    src/box_link.cpp
    src/frames.cpp
    src/link_keeper.cpp
    src/proofs.cpp
    src/sound_stream.cpp
)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${BRIDGE_LINK_SOURCES} INCLUDE_DIRS include REQUIRES box_core PRIV_REQUIRES json mbedtls)
else()
    add_library(bridge_link STATIC ${BRIDGE_LINK_SOURCES})
    target_include_directories(bridge_link PUBLIC include)
    target_link_libraries(bridge_link PUBLIC box_core PRIVATE cjson mbedcrypto_hmac)
    target_compile_features(bridge_link PUBLIC cxx_std_17)
    target_compile_options(bridge_link PRIVATE -Wall -Wextra -Werror)
endif()
