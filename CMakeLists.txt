cmake_minimum_required(VERSION 3.21)
project(xerotop-qt VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(XEROTOP_BUILD_TESTS "Build the C++ common tests" ON)
option(XEROTOP_BUILD_APP "Build the xerotop-qt application" ON)

set(XEROTOP_COMMON_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/cpp/common")
set(XEROTOP_THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

find_package(Threads REQUIRED)

# ----Embedded theme presets -------------------------------------------------
# The Rust bar compiled themes/*.toml into the binary with include_str!. Generate
# the same table here so the C++ build has the presets even without a config
# directory.

set(XEROTOP_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(XEROTOP_EMBEDDED_THEMES_SRC "${XEROTOP_GENERATED_DIR}/embedded_themes.cpp")
file(MAKE_DIRECTORY "${XEROTOP_GENERATED_DIR}")

set(XEROTOP_EMBEDDED_THEME_NAMES breeze breeze-light gkrellm gkrellmdefault nyz)
file(WRITE "${XEROTOP_EMBEDDED_THEMES_SRC}"
    "#include \"theme.h\"\n\nnamespace xerotop {\nconst std::vector<EmbeddedTheme> &embeddedThemes() {\n    static const std::vector<EmbeddedTheme> themes = {\n")
foreach(theme_name IN LISTS XEROTOP_EMBEDDED_THEME_NAMES)
    set(theme_file "${CMAKE_CURRENT_SOURCE_DIR}/themes/${theme_name}.toml")
    if(NOT EXISTS "${theme_file}")
        message(FATAL_ERROR "Missing embedded theme: ${theme_file}")
    endif()
    file(READ "${theme_file}" theme_text)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${theme_file}")
    string(REPLACE ";" "\\;" theme_text "${theme_text}")
    file(APPEND "${XEROTOP_EMBEDDED_THEMES_SRC}"
        "        {\"${theme_name}\", R\"XEROTOP(\n${theme_text})XEROTOP\"},\n")
endforeach()
file(APPEND "${XEROTOP_EMBEDDED_THEMES_SRC}"
    "    };\n    return themes;\n}\n\n} // namespace xerotop\n")

# ---- shared common library -------------------------------------------------

add_library(xerotop_common STATIC
    cpp/common/alerts.cpp
    cpp/common/alerts.h
    cpp/common/chart_scale.cpp
    cpp/common/chart_scale.h
    cpp/common/config.cpp
    cpp/common/config.h
    cpp/common/header.cpp
    cpp/common/header.h
    cpp/common/merge.cpp
    cpp/common/merge.h
    cpp/common/palette.cpp
    cpp/common/palette.h
    cpp/common/panel_kinds.cpp
    cpp/common/panel_kinds.h
    cpp/common/sensors.cpp
    cpp/common/sensors.h
    cpp/common/text_format.cpp
    cpp/common/text_format.h
    cpp/common/theme.cpp
    cpp/common/theme.h
    cpp/common/tier.cpp
    cpp/common/tier.h
    cpp/common/toml_util.h
    "${XEROTOP_EMBEDDED_THEMES_SRC}")

target_include_directories(xerotop_common PUBLIC
    "${XEROTOP_COMMON_INCLUDE_DIR}"
    "${XEROTOP_THIRD_PARTY_DIR}")

target_compile_options(xerotop_common PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(xerotop_common PUBLIC Threads::Threads)

# ---- tests -----------------------------------------------------------------

if(XEROTOP_BUILD_TESTS)
    enable_testing()

    add_executable(xerotop_common_tests
        cpp/common/tests/test_common.cpp)

    target_link_libraries(xerotop_common_tests PRIVATE xerotop_common)
    target_compile_options(xerotop_common_tests PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_definitions(xerotop_common_tests PRIVATE
        XEROTOP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

    add_test(NAME xerotop_common_tests COMMAND xerotop_common_tests)

    # The drag-trace analyzer validates its own detector on synthetic traces.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME xerotop_drag_trace_analyzer
            COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/analyze_drag_trace.py" --selftest)
    endif()
endif()

# ---- application -----------------------------------------------------------

if(XEROTOP_BUILD_APP)
    add_subdirectory(cpp)
endif()

# ---- install ---------------------------------------------------------------

include(GNUInstallDirs)

install(FILES
    assets/cc.xeron.xerotop-qt.desktop
    assets/cc.xeron.xerotop-qt-prefs.desktop
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES assets/cc.xeron.xerotop-qt.svg
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(FILES LICENSE
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/xerotop-qt")
