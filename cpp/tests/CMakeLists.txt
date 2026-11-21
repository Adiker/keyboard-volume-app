cmake_minimum_required(VERSION 3.20)

find_package(GTest REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Test Widgets)

# For smoke tests that link against full source files:
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBPULSE  REQUIRED IMPORTED_TARGET libpulse)
pkg_check_modules(LIBEVDEV  REQUIRED IMPORTED_TARGET libevdev)
pkg_check_modules(LIBPIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(TAGLIB    REQUIRED IMPORTED_TARGET taglib)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# ─── test_logging ───────────────────────────────────────────────────────────────
add_executable(test_logging
    test_logging.cpp
    ../src/logging.cpp
)
target_include_directories(test_logging PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_logging PRIVATE
    GTest::gtest_main
    Qt6::Core
)
add_test(NAME test_logging COMMAND test_logging)

# ─── test_config ────────────────────────────────────────────────────────────────
add_executable(test_config
    test_config.cpp
    ../src/config.cpp
    ../src/appaudiofilters.cpp
)
target_include_directories(test_config PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_config PRIVATE
    GTest::gtest_main
    Qt6::Core
)
add_test(NAME test_config COMMAND test_config)

# ─── test_i18n ──────────────────────────────────────────────────────────────────
add_executable(test_i18n
    test_i18n.cpp
    ../src/i18n.cpp
)
target_include_directories(test_i18n PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_i18n PRIVATE
    GTest::gtest_main
    Qt6::Core
)
add_test(NAME test_i18n COMMAND test_i18n)

# ─── test_aboutdialog ───────────────────────────────────────────────────────────
add_executable(test_aboutdialog
    test_aboutdialog.cpp
    ../src/aboutdialog.cpp
    ../src/i18n.cpp
    ../resources.qrc
)
target_compile_definitions(test_aboutdialog PRIVATE
    PROJECT_LICENSE_PATH="${CMAKE_SOURCE_DIR}/../LICENSE"
)
target_include_directories(test_aboutdialog PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_aboutdialog PRIVATE
    GTest::gtest
    Qt6::Core
    Qt6::Widgets
)
add_test(NAME test_aboutdialog COMMAND test_aboutdialog)

# ─── test_kvctlcommand ────────────────────────────────────────────────────────
add_executable(test_kvctlcommand
    test_kvctlcommand.cpp
    ../src/kvctlcommand.cpp
)
target_include_directories(test_kvctlcommand PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_kvctlcommand PRIVATE
    GTest::gtest_main
    Qt6::Core
)
add_test(NAME test_kvctlcommand COMMAND test_kvctlcommand)

# ─── test_kvctloutput ─────────────────────────────────────────────────────────
add_executable(test_kvctloutput
    test_kvctloutput.cpp
    ../src/kvctloutput.cpp
)
target_include_directories(test_kvctloutput PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_kvctloutput PRIVATE
    GTest::gtest_main
    Qt6::Core
    Qt6::DBus
)
add_test(NAME test_kvctloutput COMMAND test_kvctloutput)

set(TEST_PWUTILS_SOURCES
    ../src/pwutils.cpp
    ../src/pwsession.cpp
    ../src/pwclientfilter.cpp
    ../src/pwnodecontrol.cpp
)

set(TEST_VOLUME_CONTROLLER_SOURCES
    ../src/volumecontroller.cpp
    ../src/paworker.cpp
    ../src/pawatcherthread.cpp
    ../src/pabackend_helpers.cpp
    ../src/pabackend_pulse.cpp
)

# ─── test_volumecontroller (smoke) ──────────────────────────────────────────────
add_executable(test_volumecontroller
    test_volumecontroller.cpp
    ${TEST_VOLUME_CONTROLLER_SOURCES}
    ../src/config.cpp
    ../src/appaudiofilters.cpp
    ${TEST_PWUTILS_SOURCES}
)
target_include_directories(test_volumecontroller PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_volumecontroller PRIVATE
    GTest::gtest_main
    Qt6::Core
    Qt6::Test
    PkgConfig::LIBPULSE
    PkgConfig::LIBPIPEWIRE
)
add_test(NAME test_volumecontroller COMMAND test_volumecontroller)

# ─── test_paworker (deterministic mock-backend reconnect/pending/ducking) ───────
add_executable(test_paworker
    test_paworker.cpp
    ../src/paworker.cpp
    ../src/pabackend_helpers.cpp
    ../src/pabackend_pulse.cpp
    ../src/pawatcherthread.cpp
    ../src/config.cpp
    ../src/appaudiofilters.cpp
    ${TEST_PWUTILS_SOURCES}
)
target_include_directories(test_paworker PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_paworker PRIVATE
    GTest::gtest
    Qt6::Core
    Qt6::Test
    PkgConfig::LIBPULSE
    PkgConfig::LIBPIPEWIRE
)
add_test(NAME test_paworker COMMAND test_paworker)

# ─── test_appmatcher ──────────────────────────────────────────────────────────
add_executable(test_appmatcher
    test_appmatcher.cpp
)
target_include_directories(test_appmatcher PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_appmatcher PRIVATE
    GTest::gtest_main
    Qt6::Core
)
add_test(NAME test_appmatcher COMMAND test_appmatcher)

# ─── test_pwutils ──────────────────────────────────────────────────────────────
add_executable(test_pwutils
    test_pwutils.cpp
    ../src/appaudiofilters.cpp
    ${TEST_PWUTILS_SOURCES}
)
target_include_directories(test_pwutils PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_pwutils PRIVATE
    GTest::gtest_main
    Qt6::Core
    PkgConfig::LIBPIPEWIRE
)
add_test(NAME test_pwutils COMMAND test_pwutils)

# Callback-level regression for object-local versus connection errors.
add_executable(test_pwerrors test_pwerrors.cpp ../src/pwsession.cpp)
target_include_directories(test_pwerrors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_pwerrors PRIVATE GTest::gtest_main Qt6::Core PkgConfig::LIBPIPEWIRE)
add_test(NAME test_pwerrors COMMAND test_pwerrors)

# Full PipeWire integration is opt-in because it starts private PipeWire,
# pipewire-pulse, WirePlumber and D-Bus daemons and requires their CLI tools.
option(ENABLE_PIPEWIRE_INTEGRATION_TESTS
       "Run isolated PipeWire visible-volume integration regression" OFF)
if(ENABLE_PIPEWIRE_INTEGRATION_TESTS)
    # Small non-installed helper that exposes the exact values read through the
    # production libpipewire parser.
    add_executable(pw_volume_test_helper
        pw_volume_test_helper.cpp
        ../src/appaudiofilters.cpp
        ${TEST_PWUTILS_SOURCES}
    )
    target_include_directories(pw_volume_test_helper PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
    )
    target_link_libraries(pw_volume_test_helper PRIVATE
        Qt6::Core
        PkgConfig::LIBPIPEWIRE
    )
endif()

# ─── test_inputhandler (API-only, no device needed) ─────────────────────────────
add_executable(test_inputhandler
    test_inputhandler.cpp
    ../src/inputhandler.cpp
    ../src/evdevdevice.cpp
)
target_include_directories(test_inputhandler PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_inputhandler PRIVATE
    GTest::gtest_main
    Qt6::Core
    Qt6::Test
    PkgConfig::LIBEVDEV
)
add_test(NAME test_inputhandler COMMAND test_inputhandler)

# ─── test_osdwindow ────────────────────────────────────────────────────────────
add_executable(test_osdwindow
    test_osdwindow.cpp
    ../src/osdwindow.cpp
    ../src/osdlabelformat.cpp
    ../src/config.cpp
    ../src/appaudiofilters.cpp
    ../src/i18n.cpp
)
target_include_directories(test_osdwindow PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_osdwindow PRIVATE
    GTest::gtest
    Qt6::Core
    Qt6::Widgets
)
add_test(NAME test_osdwindow COMMAND test_osdwindow)

# Exercise the production layer-shell path only on an explicitly selected
# compositor. Normal headless test runs skip this case.
if(LayerShellQt_FOUND)
    add_executable(test_osdwindow_wayland
        test_osdwindow_wayland.cpp
        ../src/osdwindow.cpp
        ../src/osdlabelformat.cpp
        ../src/config.cpp
        ../src/appaudiofilters.cpp
        ../src/i18n.cpp
    )
    target_include_directories(test_osdwindow_wayland PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
    )
    target_compile_definitions(test_osdwindow_wayland PRIVATE HAVE_LAYER_SHELL_QT)
    target_link_libraries(test_osdwindow_wayland PRIVATE
        GTest::gtest
        Qt6::Widgets
        Qt6::Test
        LayerShellQt::Interface
    )
    add_test(NAME test_osdwindow_wayland COMMAND test_osdwindow_wayland)
endif()

# ─── test_osdlabelformat ─────────────────────────────────────────────────────
add_executable(test_osdlabelformat
    test_osdlabelformat.cpp
    ../src/osdlabelformat.cpp
)
target_include_directories(test_osdlabelformat PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_osdlabelformat PRIVATE
    GTest::gtest_main
    Qt6::Core
)
add_test(NAME test_osdlabelformat COMMAND test_osdlabelformat)

# ─── test_dbusinterface ──────────────────────────────────────────────────────
add_executable(test_dbusinterface
    test_dbusinterface.cpp
    ../src/dbusinterface.cpp
    ../src/config.cpp
    ../src/appaudiofilters.cpp
    ${TEST_VOLUME_CONTROLLER_SOURCES}
    ${TEST_PWUTILS_SOURCES}
)
target_include_directories(test_dbusinterface PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_link_libraries(test_dbusinterface PRIVATE
    GTest::gtest_main
    Qt6::Core
    Qt6::DBus
    Qt6::Test
    PkgConfig::LIBPULSE
    PkgConfig::LIBPIPEWIRE
)
add_test(NAME test_dbusinterface COMMAND test_dbusinterface)

# Exercise the production tray/D-Bus connection on a private session bus.
add_executable(test_tray_dbus
    test_tray_dbus.cpp
    ../src/trayapp.cpp ../src/dbusinterface.cpp ../src/config.cpp
    ${TEST_VOLUME_CONTROLLER_SOURCES} ${TEST_PWUTILS_SOURCES} ../src/appaudiofilters.cpp
    ../src/inputhandler.cpp ../src/evdevdevice.cpp ../src/i18n.cpp
    ../src/aboutdialog.cpp ../src/settingsdialog.cpp ../src/appselectordialog.cpp
    ../src/applistwidget.cpp ../src/profileeditdialog.cpp ../src/sceneeditdialog.cpp
    ../src/mprisclient.cpp
)
target_include_directories(test_tray_dbus PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_tray_dbus PRIVATE
    GTest::gtest Qt6::Core Qt6::Widgets Qt6::DBus Qt6::Network Qt6::Test
    PkgConfig::LIBPULSE PkgConfig::LIBPIPEWIRE PkgConfig::LIBEVDEV PkgConfig::TAGLIB)
find_program(DBUS_RUN_SESSION dbus-run-session)
if(DBUS_RUN_SESSION)
    add_test(NAME test_tray_dbus COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:test_tray_dbus>)
else()
    message(WARNING "test_tray_dbus: dbus-run-session not found; test not registered")
endif()

# ─── test_app (headless App coordinator wiring on private session D-Bus) ───────
add_executable(test_app
    test_app.cpp
    ../src/app.cpp
    ../src/albumartcache.cpp
    ../src/osdwindow.cpp
    ../src/osdlabelformat.cpp
    ../src/trayapp.cpp
    ../src/dbusinterface.cpp
    ../src/mprisinterface.cpp
    ../src/mprisclient.cpp
    ../src/config.cpp
    ${TEST_VOLUME_CONTROLLER_SOURCES}
    ${TEST_PWUTILS_SOURCES}
    ../src/appaudiofilters.cpp
    ../src/inputhandler.cpp
    ../src/evdevdevice.cpp
    ../src/i18n.cpp
    ../src/aboutdialog.cpp
    ../src/deviceselector.cpp
    ../src/settingsdialog.cpp
    ../src/appselectordialog.cpp
    ../src/applistwidget.cpp
    ../src/profileeditdialog.cpp
    ../src/sceneeditdialog.cpp
    ../src/windowtracker.cpp
    ../src/windowtracker_ipc.cpp
    ../resources.qrc
)
target_include_directories(test_app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_app PRIVATE
    GTest::gtest
    Qt6::Core
    Qt6::Widgets
    Qt6::DBus
    Qt6::Network
    Qt6::Test
    PkgConfig::LIBPULSE
    PkgConfig::LIBPIPEWIRE
    PkgConfig::LIBEVDEV
    PkgConfig::TAGLIB
    PkgConfig::XCB
)
if(DBUS_RUN_SESSION)
    add_test(NAME test_app COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:test_app>)
else()
    message(WARNING "test_app: dbus-run-session not found; test not registered")
endif()

if(ENABLE_PIPEWIRE_INTEGRATION_TESTS)
    add_test(
        NAME integration_pipewire_visible_volume
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/integration_pipewire_visible_volume.sh
                ${CMAKE_BINARY_DIR}
    )
    set_tests_properties(integration_pipewire_visible_volume PROPERTIES
        LABELS "integration;pipewire"
        TIMEOUT 60
        RUN_SERIAL TRUE
    )
endif()

# ─── test_mprisclient (requires session D-Bus; skipped automatically otherwise) ─
find_package(Qt6 QUIET COMPONENTS DBus)
if(Qt6DBus_FOUND)
    add_executable(test_mprisclient
        test_mprisclient.cpp
        ../src/mprisclient.cpp
        ../src/config.cpp
        ../src/appaudiofilters.cpp
    )
    target_include_directories(test_mprisclient PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
    )
    target_link_libraries(test_mprisclient PRIVATE
        GTest::gtest
        Qt6::Core
        Qt6::DBus
        Qt6::Test
        PkgConfig::TAGLIB
    )
    # Tests skip themselves via GTEST_SKIP() when D-Bus is unavailable.
    # In CI, wrap with: dbus-run-session -- ctest -R test_mprisclient
    add_test(NAME test_mprisclient COMMAND test_mprisclient)
    message(STATUS "test_mprisclient: enabled (Qt6::DBus found)")
else()
    message(STATUS "test_mprisclient: SKIPPED (Qt6::DBus not found)")
endif()

# Startup handoff uses the production thread with simulated evdev/uinput and
# real epoll. The runner requires Linux user/mount namespaces to hide hardware.
option(ENABLE_INPUT_STARTUP_TESTS "Run isolated input startup handoff tests" OFF)
if(ENABLE_INPUT_STARTUP_TESTS)
    add_executable(test_inputstartup
        test_inputstartup.cpp
        ../src/inputhandler.cpp
        ../src/evdevdevice.cpp
    )
    target_include_directories(test_inputstartup PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
    target_link_libraries(test_inputstartup PRIVATE GTest::gtest Qt6::Core PkgConfig::LIBEVDEV)
    foreach(symbol open close ioctl epoll_ctl libevdev_kernel_set_led_value libevdev_new_from_fd libevdev_free
            libevdev_grab libevdev_next_event libevdev_has_event_pending
            libevdev_uinput_create_from_device libevdev_uinput_destroy
            libevdev_uinput_get_fd libevdev_uinput_get_devnode libevdev_uinput_write_event)
        target_link_options(test_inputstartup PRIVATE "LINKER:--wrap=${symbol}")
    endforeach()
    add_test(NAME test_inputstartup COMMAND bash
        ${CMAKE_CURRENT_SOURCE_DIR}/run_inputstartup_test.sh $<TARGET_FILE:test_inputstartup>)
    set_tests_properties(test_inputstartup PROPERTIES TIMEOUT 30 LABELS "integration;input")
endif()

# KWin + Wayland IPC focus tracker integration on a private session bus.
add_executable(test_windowtracker
    test_windowtracker.cpp
    ../src/windowtracker.cpp
    ../src/windowtracker_ipc.cpp
)
target_include_directories(test_windowtracker PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_windowtracker PRIVATE GTest::gtest Qt6::Core Qt6::DBus Qt6::Test PkgConfig::XCB)
add_test(NAME test_windowtracker COMMAND dbus-run-session -- $<TARGET_FILE:test_windowtracker>)

# Built on request for a live, opt-in KWin integration check; not run by CTest.
add_executable(kwin_tracker_live EXCLUDE_FROM_ALL
    kwin_tracker_live.cpp
    ../src/windowtracker.cpp
    ../src/windowtracker_ipc.cpp
)
set_target_properties(kwin_tracker_live PROPERTIES EXPORT_COMPILE_COMMANDS OFF)
target_include_directories(kwin_tracker_live PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(kwin_tracker_live PRIVATE Qt6::Core Qt6::DBus PkgConfig::XCB)
