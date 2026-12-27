layerc_add_test(layerc_linux_evdev_input_tests
    SOURCES tests/linux_evdev_input_tests.cpp
    LINK layerc_evdev TIMEOUT 30 LABELS required headless evdev)
layerc_add_test(layerc_linux_evdev_codes_tests
    SOURCES tests/linux_evdev_codes_tests.cpp
    LINK layerc_evdev TIMEOUT 30 LABELS required headless evdev)
# With X11 built, the same expectations also check its key and button tables.
# Those are pure functions; the test opens no display.
if(TARGET layerc_x11)
    target_link_libraries(layerc_linux_evdev_codes_tests PRIVATE layerc_x11)
    target_compile_definitions(layerc_linux_evdev_codes_tests PRIVATE LAYERC_TEST_X11_CODES=1)
endif()

# The daemon route needs no display server.
if(TARGET layerc_daemon_linux)
    layerc_add_test(layerc_linux_evdev_daemon_tests
        SOURCES tests/linux_evdev_daemon_tests.cpp
        LINK layerc_daemon_linux TIMEOUT 30 LABELS required headless evdev)
endif()

add_test(NAME layerc_linux_evdev_boundary
    COMMAND ${CMAKE_COMMAND} "-DLAYERC_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${PROJECT_SOURCE_DIR}/tools/tests/test_evdev_boundary.cmake")
set_tests_properties(layerc_linux_evdev_boundary PROPERTIES
    TIMEOUT 10 LABELS "required;headless;evdev")
