# Host unit tests for the Box Core. Run them with scripts/test-host.sh.
cmake_minimum_required(VERSION 3.16)
project(sanja_box_host_tests C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
    URL_HASH SHA256=7b42b4d6ed48810c5362c265a17faebe90dc2373c885e5216439d37927f02926
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# cJSON, the same version ESP-IDF 5.5 ships as its `json` component.
FetchContent_Declare(
    cjson
    URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.18.tar.gz
    URL_HASH SHA256=3aa806844a03442c00769b83e99970be70fbef03735ff898f4811dd03b9f5ee5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR no-cmake  # only the sources; the library is defined below
)
FetchContent_MakeAvailable(cjson)
add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../components/box_core box_core)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../components/http_api http_api)

# HMAC-SHA256 from the mbedtls ESP-IDF ships, so the tests run the firmware's
# own cryptography.
set(MBEDTLS_DIR $ENV{IDF_PATH}/components/mbedtls/mbedtls)
if(NOT EXISTS ${MBEDTLS_DIR}/library/md.c)
    message(FATAL_ERROR "mbedtls not found below IDF_PATH: run scripts/test-host.sh")
endif()
add_library(mbedcrypto_hmac STATIC
    ${MBEDTLS_DIR}/library/constant_time.c
    ${MBEDTLS_DIR}/library/md.c
    ${MBEDTLS_DIR}/library/platform_util.c
    ${MBEDTLS_DIR}/library/sha256.c
)
target_include_directories(mbedcrypto_hmac PUBLIC ${MBEDTLS_DIR}/include)
target_compile_definitions(mbedcrypto_hmac PUBLIC
    MBEDTLS_CONFIG_FILE="${CMAKE_CURRENT_SOURCE_DIR}/mbedtls_config.h")
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../components/bridge_link bridge_link)

add_executable(box_core_tests
    card_feedback_test.cpp
    sd_playback_test.cpp
    position_test.cpp
    buttons_test.cpp
    progress_ring_test.cpp
    volume_test.cpp
    parent_accounts_test.cpp
    wifi_setup_test.cpp
    button_combinations_test.cpp
    now_playing_test.cpp
    spotify_connection_test.cpp
    cards_test.cpp
    power_test.cpp
    spotify_playback_test.cpp
    spotify_skip_test.cpp
    firmware_update_test.cpp
    boot_confirmation_test.cpp
    settings_test.cpp
    sd_management_test.cpp
    bridge_pairing_test.cpp
)
target_link_libraries(box_core_tests PRIVATE box_core GTest::gtest_main)
target_compile_options(box_core_tests PRIVATE -Wall -Wextra -Werror)

# Seam 2: the HTTP API against the shared contract (api/contract.json).
add_executable(api_contract_tests
    api_contract_test.cpp
)
target_link_libraries(api_contract_tests PRIVATE http_api box_core cjson GTest::gtest_main)
target_compile_options(api_contract_tests PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(api_contract_tests PRIVATE
    SANJA_API_CONTRACT="${CMAKE_CURRENT_SOURCE_DIR}/../../api/contract.json")
# The scenarios are discovered as tests after a build: a changed contract
# rebuilds the test so new scenarios are not missed.
set_source_files_properties(api_contract_test.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../../api/contract.json")

# The box's end of the link to the Spotify Bridge, against the test vectors
# shared with the bridge service (api/bridge-link.json).
add_executable(bridge_link_tests
    bridge_link_test.cpp
    sound_stream_test.cpp
)
target_link_libraries(bridge_link_tests PRIVATE bridge_link cjson GTest::gtest_main)
target_compile_options(bridge_link_tests PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(bridge_link_tests PRIVATE
    SANJA_BRIDGE_LINK_VECTORS="${CMAKE_CURRENT_SOURCE_DIR}/../../api/bridge-link.json")

# The box's end in the test of the whole chain (scripts/test-bridge-chain.sh).
# It runs in another image, so it brings its C++ library with it.
add_executable(chain_box chain_box.cpp)
target_link_libraries(chain_box PRIVATE bridge_link)
target_compile_options(chain_box PRIVATE -Wall -Wextra -Werror)
target_link_options(chain_box PRIVATE -static-libstdc++ -static-libgcc)

enable_testing()
include(GoogleTest)
gtest_discover_tests(box_core_tests)
gtest_discover_tests(api_contract_tests)
gtest_discover_tests(bridge_link_tests)
