find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Gui)

add_library(xerotop_prefs STATIC
    prefs_window.cpp
    prefs_window.h
    document.cpp
    document.h
    widgets.cpp
    widgets.h
    slider_row.cpp
    slider_row.h
    bridge.cpp
    bridge.h
    pages/detail.cpp
    pages/detail.h
    pages/detail_helpers.cpp
    pages/detail_helpers.h
    pages/detail_sensors.cpp
    pages/general.cpp
    pages/general.h
    pages/layout.cpp
    pages/layout.h
    pages/page.h
    pages/panels.cpp
    pages/panels.h
    pages/theme.cpp
    pages/theme.h
    theme_import.cpp
    theme_import.h
    settings_import.cpp
    settings_import.h
    gkrellm_import.cpp
    gkrellm_import.h
    gkrellm_default_art.cpp
    gkrellm_default_art.h
    gkrellm_default.qrc)

set_target_properties(xerotop_prefs PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)

target_include_directories(xerotop_prefs PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# `cpp` lets pages include the common schema headers unambiguously (a page's
# own theme.h would otherwise shadow cpp/common/theme.h).
target_include_directories(xerotop_prefs PRIVATE "${CMAKE_SOURCE_DIR}/cpp")
target_link_libraries(xerotop_prefs PUBLIC
    xerotop_common
    xerotop_bar
    Qt6::Widgets
    Qt6::Gui)
target_compile_options(xerotop_prefs PRIVATE -Wall -Wextra -Wpedantic)

if(XEROTOP_BUILD_TESTS)
    add_executable(xerotop_prefs_tests tests/test_prefs.cpp)
    target_link_libraries(xerotop_prefs_tests PRIVATE xerotop_prefs Qt6::Widgets)
    target_compile_options(xerotop_prefs_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME xerotop_prefs_tests COMMAND xerotop_prefs_tests)
    set_tests_properties(xerotop_prefs_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
