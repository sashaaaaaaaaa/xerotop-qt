find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Gui Network DBus)
find_package(LayerShellQt REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb)

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

# Wayland client protocols with no Qt/KF binding: generate C glue from XML.
set(XEROTOP_PROTOCOL_DIR "${CMAKE_CURRENT_BINARY_DIR}/protocols")
file(MAKE_DIRECTORY "${XEROTOP_PROTOCOL_DIR}")

set(XEROTOP_WLR_PROTOCOL_XML
    "${PROJECT_SOURCE_DIR}/third_party/protocols/wlr-foreign-toplevel-management-unstable-v1.xml")
set(XEROTOP_WLR_PROTOCOL_STEM
    "${XEROTOP_PROTOCOL_DIR}/wlr-foreign-toplevel-management-unstable-v1")
add_custom_command(
    OUTPUT "${XEROTOP_WLR_PROTOCOL_STEM}-client-protocol.h"
           "${XEROTOP_WLR_PROTOCOL_STEM}-protocol.c"
    COMMAND "${WAYLAND_SCANNER}" client-header "${XEROTOP_WLR_PROTOCOL_XML}"
            "${XEROTOP_WLR_PROTOCOL_STEM}-client-protocol.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${XEROTOP_WLR_PROTOCOL_XML}"
            "${XEROTOP_WLR_PROTOCOL_STEM}-protocol.c"
    DEPENDS "${XEROTOP_WLR_PROTOCOL_XML}"
    VERBATIM)

set(XEROTOP_REL_POINTER_XML
    "${PROJECT_SOURCE_DIR}/third_party/protocols/relative-pointer-unstable-v1.xml")
set(XEROTOP_REL_POINTER_STEM
    "${XEROTOP_PROTOCOL_DIR}/relative-pointer-unstable-v1")
add_custom_command(
    OUTPUT "${XEROTOP_REL_POINTER_STEM}-client-protocol.h"
           "${XEROTOP_REL_POINTER_STEM}-protocol.c"
    COMMAND "${WAYLAND_SCANNER}" client-header "${XEROTOP_REL_POINTER_XML}"
            "${XEROTOP_REL_POINTER_STEM}-client-protocol.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${XEROTOP_REL_POINTER_XML}"
            "${XEROTOP_REL_POINTER_STEM}-protocol.c"
    DEPENDS "${XEROTOP_REL_POINTER_XML}"
    VERBATIM)

add_library(xerotop_wlr_protocols STATIC
    "${XEROTOP_WLR_PROTOCOL_STEM}-protocol.c"
    "${XEROTOP_WLR_PROTOCOL_STEM}-client-protocol.h"
    "${XEROTOP_REL_POINTER_STEM}-protocol.c"
    "${XEROTOP_REL_POINTER_STEM}-client-protocol.h")
target_include_directories(xerotop_wlr_protocols PUBLIC "${XEROTOP_PROTOCOL_DIR}")
target_link_libraries(xerotop_wlr_protocols PUBLIC PkgConfig::WAYLAND_CLIENT)
set_target_properties(xerotop_wlr_protocols PROPERTIES AUTOMOC OFF)

add_library(xerotop_bar STATIC
    bar_controller.cpp
    bar_controller.h
    bar_window.cpp
    bar_window.h
    scheduler.cpp
    scheduler.h
    style.cpp
    style.h
    theme_assets.cpp
    theme_assets.h
    metrics/metrics.cpp
    metrics/metrics.h
    metrics/mail_sampler.cpp
    metrics/mail_sampler.h
    metrics/temp_sampler.cpp
    metrics/temp_sampler.h
    metrics/weather_sampler.cpp
    metrics/weather_sampler.h
    widgets/meter_widgets.cpp
    widgets/meter_widgets.h
    panels/panel.h
    panels/panels.cpp
    panels/panel_util.cpp
    panels/panel_util.h
    panels/metric_panels.cpp
    panels/metric_panels.h
    panels/info_panels.cpp
    panels/info_panels.h
    panels/system_panels.cpp
    panels/system_panels.h
    panels/header_panel.cpp
    panels/header_panel.h
    platform/power.cpp
    platform/power.h
    platform/icons.cpp
    platform/icons.h
    platform/taskbar.cpp
    platform/taskbar.h
    platform/tray.cpp
    platform/tray.h
    platform/relative_pointer.cpp
    platform/relative_pointer.h
    platform/theme_switch.cpp
    platform/theme_switch.h)

set_target_properties(xerotop_bar PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)

target_include_directories(xerotop_bar PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xerotop_bar PUBLIC
    xerotop_common
    xerotop_wlr_protocols
    Qt6::Widgets
    Qt6::Gui
    Qt6::Network
    Qt6::DBus
    LayerShellQt::Interface
    PkgConfig::ALSA
    PkgConfig::WAYLAND_CLIENT
    PkgConfig::XCB)
target_compile_options(xerotop_bar PRIVATE -Wall -Wextra -Wpedantic)

if(XEROTOP_BUILD_TESTS)
    add_executable(xerotop_bar_tests tests/test_bar_controller.cpp)
    target_link_libraries(xerotop_bar_tests PRIVATE xerotop_bar Qt6::Core)
    target_compile_options(xerotop_bar_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME xerotop_bar_tests COMMAND xerotop_bar_tests)

    add_executable(xerotop_metrics_tests tests/test_metrics.cpp)
    target_link_libraries(xerotop_metrics_tests PRIVATE xerotop_bar Qt6::Core)
    target_compile_options(xerotop_metrics_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME xerotop_metrics_tests COMMAND xerotop_metrics_tests)

    add_executable(xerotop_header_tests tests/test_header_panel.cpp)
    target_link_libraries(xerotop_header_tests PRIVATE xerotop_bar Qt6::Widgets)
    target_compile_options(xerotop_header_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME xerotop_header_tests COMMAND xerotop_header_tests)
    set_tests_properties(xerotop_header_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(xerotop_sensor_tests tests/test_sensor_panel.cpp)
    target_link_libraries(xerotop_sensor_tests PRIVATE xerotop_bar Qt6::Widgets)
    target_compile_options(xerotop_sensor_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME xerotop_sensor_tests COMMAND xerotop_sensor_tests)
    set_tests_properties(xerotop_sensor_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(xerotop_theme_style_tests tests/test_theme_style.cpp)
    target_link_libraries(xerotop_theme_style_tests PRIVATE xerotop_bar Qt6::Widgets)
    target_compile_options(xerotop_theme_style_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME xerotop_theme_style_tests COMMAND xerotop_theme_style_tests)
    set_tests_properties(xerotop_theme_style_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

add_executable(xerotop_floating_drag_tests
    tests/test_floating_drag.cpp
)
target_include_directories(xerotop_floating_drag_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(xerotop_floating_drag_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME xerotop_floating_drag_tests COMMAND xerotop_floating_drag_tests)
