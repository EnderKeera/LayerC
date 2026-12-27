# Passive evdev provider. layerc_daemon_linux links it into the session engine;
# src/daemon/linux/evdev_route owns the opt-in, demand and event-loop wiring.
add_library(layerc_evdev STATIC
    src/platform/linux/evdev_codes.cpp
    src/platform/linux/evdev_input.cpp)
target_include_directories(layerc_evdev PUBLIC src/platform/linux)
target_link_libraries(layerc_evdev PUBLIC layerc_core layerc_runtime)
layerc_enable_warnings(layerc_evdev)
