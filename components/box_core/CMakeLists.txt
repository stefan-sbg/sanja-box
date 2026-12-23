# Box Core: the hardware-independent behaviour of the box.
# Built as an ESP-IDF component for the firmware and as a plain static
# library for the host tests (test/host). It must not depend on ESP-IDF.
set(BOX_CORE_SOURCES
    src/battery_monitor.cpp
    src/bridge_pairing.cpp
    src/learning.cpp
    src/power_policy.cpp
    src/box_core.cpp
    src/card_registry.cpp
    src/led_presenter.cpp
    src/playback.cpp
    src/sd_folder.cpp
    src/file_names.cpp
    src/sd_folders.cpp
    src/position_keeper.cpp
    src/volume_policy.cpp
    src/networking.cpp
    src/parent_accounts.cpp
    src/control_mapping.cpp
    src/firmware_update.cpp
    src/settings_rules.cpp
    src/spotify_connection.cpp
)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${BOX_CORE_SOURCES} INCLUDE_DIRS include)
else()
    add_library(box_core STATIC ${BOX_CORE_SOURCES})
    target_include_directories(box_core PUBLIC include)
    target_compile_features(box_core PUBLIC cxx_std_17)
    target_compile_options(box_core PRIVATE -Wall -Wextra -Werror)
endif()
