# Host unit tests for the Box Core. Run them with scripts/test-host.sh.
cmake_minimum_required(VERSION 3.16)
project(sanja_box_host_tests CXX)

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

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../components/box_core box_core)

add_executable(box_core_tests
    card_feedback_test.cpp
    sd_playback_test.cpp
    position_test.cpp
    buttons_test.cpp
    progress_ring_test.cpp
    volume_test.cpp
    power_test.cpp
)
target_link_libraries(box_core_tests PRIVATE box_core GTest::gtest_main)
target_compile_options(box_core_tests PRIVATE -Wall -Wextra -Werror)

enable_testing()
include(GoogleTest)
gtest_discover_tests(box_core_tests)
