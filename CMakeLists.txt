# Clackworks — top-level build.
#
# Targets:
#   clack_core   libclack: the simulator and game rules (pure C17, no SDL)
#   clack_api    the command layer shared by headless mode, MCP and the GUI
#   clack_gui    the SDL3 GUI (with CLACK_GUI)
#   clackworks   the single game binary
#   unit_tests   unit-test runner (see tests/)

cmake_minimum_required(VERSION 3.21)

project(clackworks
    VERSION 0.0.1
    DESCRIPTION "A game about building computers from relays upward"
    LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(CLACK_WERROR     "Treat compiler warnings as errors"            OFF)
option(CLACK_SANITIZE   "Build with AddressSanitizer and UBSan (GCC/Clang)" OFF)
option(CLACK_BUILD_TESTS "Build the test suite"                        ON)
option(CLACK_GUI        "Build the SDL3 GUI (SDL3 is fetched if not installed)" ON)

# ---------------------------------------------------------------------------
# Warnings and sanitizers, applied to our own targets only (not third_party).

add_library(clack_warnings INTERFACE)
if(MSVC)
    target_compile_options(clack_warnings INTERFACE /W4 /utf-8)
    # The CRT's "use the _s variant" warnings push non-portable code.
    target_compile_definitions(clack_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
    if(CLACK_WERROR)
        target_compile_options(clack_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(clack_warnings INTERFACE
        -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes
        -Wformat=2 -Wundef -Wcast-align -Wwrite-strings)
    if(CLACK_WERROR)
        target_compile_options(clack_warnings INTERFACE -Werror)
    endif()
endif()

if(CLACK_SANITIZE)
    if(MSVC)
        message(WARNING "CLACK_SANITIZE is only supported with GCC and Clang; ignoring")
    else()
        set(_clack_san -fsanitize=address,undefined -fno-omit-frame-pointer
                       -fno-sanitize-recover=undefined)
        add_compile_options(${_clack_san})
        add_link_options(${_clack_san})
    endif()
endif()

# ---------------------------------------------------------------------------
# Version header, generated from project(VERSION ...).

configure_file(core/version.h.in ${CMAKE_BINARY_DIR}/generated/clack/version.h @ONLY)

# ---------------------------------------------------------------------------
# Third-party code (vendored, built without our strict warnings).

add_library(cjson STATIC third_party/cjson/cJSON.c)
target_include_directories(cjson PUBLIC third_party/cjson)

# ---------------------------------------------------------------------------
# Game data (data/), embedded into libclack.

file(GLOB_RECURSE clack_data_inputs CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/data/*)
add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/generated/clack_data.c
    COMMAND ${CMAKE_COMMAND}
        -DDATA_DIR=${CMAKE_SOURCE_DIR}/data
        -DOUTPUT=${CMAKE_BINARY_DIR}/generated/clack_data.c
        -P ${CMAKE_SOURCE_DIR}/cmake/embed_data.cmake
    DEPENDS ${clack_data_inputs} ${CMAKE_SOURCE_DIR}/cmake/embed_data.cmake
    COMMENT "Embedding game data")

# ---------------------------------------------------------------------------
# libclack

add_library(clack_core STATIC
    core/version.c
    core/strbuf.c
    core/units.c
    core/model.c
    core/chipfile.c
    core/elaborate.c
    core/testbench.c
    core/router.c
    core/fsutil.c
    core/project.c
    core/data.c
    core/career.c
    core/career_machine.c
    core/sheet.c
    ${CMAKE_BINARY_DIR}/generated/clack_data.c
    core/netlist.c
    core/eventq.c
    core/sim.c
    core/sim_switch.c)
target_include_directories(clack_core PUBLIC
    core
    ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(clack_core PRIVATE clack_warnings)

# ---------------------------------------------------------------------------
# Command layer

add_library(clack_api STATIC
    api/error.c
    api/session.c
    api/commands.c
    api/cmd_util.c
    api/cmd_career.c
    api/cmd_chip.c
    api/cmd_edit.c
    api/cmd_project.c
    api/cmd_sim.c
    api/protocol_jsonl.c)
target_include_directories(clack_api PUBLIC api)
target_link_libraries(clack_api
    PUBLIC  clack_core cjson
    PRIVATE clack_warnings)

# ---------------------------------------------------------------------------
# The GUI (design.md §13): SDL3, used installed if CMake finds it, otherwise
# fetched and built statically.

if(CLACK_GUI)
    find_package(SDL3 CONFIG QUIET)
    if(NOT SDL3_FOUND)
        include(FetchContent)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-3.4.22
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL)
        FetchContent_MakeAvailable(SDL3)
    endif()
    add_library(clack_gui STATIC
        gui/gui.c
        gui/ui.c
        gui/audio.c
        gui/desk.c
        gui/board.c
        gui/screens.c)
    target_include_directories(clack_gui PUBLIC gui)
    target_link_libraries(clack_gui
        PUBLIC  clack_api
        PRIVATE SDL3::SDL3 clack_warnings)
endif()

# ---------------------------------------------------------------------------
# The game binary

add_executable(clackworks app/main.c)
target_link_libraries(clackworks PRIVATE clack_api clack_warnings)
if(CLACK_GUI)
    target_link_libraries(clackworks PRIVATE clack_gui)
    target_compile_definitions(clackworks PRIVATE CLACK_HAVE_GUI=1)
endif()

# ---------------------------------------------------------------------------
# Tests

if(CLACK_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
