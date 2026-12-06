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
    firmware_update_test.cpp
    boot_confirmation_test.cpp
    settings_test.cpp
    sd_management_test.cpp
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

enable_testing()
include(GoogleTest)
gtest_discover_tests(box_core_tests)
gtest_discover_tests(api_contract_tests)
