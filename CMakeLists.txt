# SPDX-License-Identifier: MIT
#
# Patraque, an OBD-II dash for the M5Stack CardputerZero. README.md has the
# commands. The arrangement is defeatist-music-player's.

cmake_minimum_required(VERSION 3.25)
project(patraque LANGUAGES C CXX ASM)

# The tag it is built from; no file here is changed for a release.
set(PATRAQUE_RELEASE v0.0.0-dev CACHE STRING "Version, as a tag: vX.Y.Z or vX.Y.Z-suffix")
if(NOT PATRAQUE_RELEASE MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+(-[A-Za-z0-9.]+)?)$")
    message(FATAL_ERROR "PATRAQUE_RELEASE is ${PATRAQUE_RELEASE}, not vX.Y.Z or vX.Y.Z-suffix")
endif()
set(PATRAQUE_VERSION "${CMAKE_MATCH_1}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
option(PATRAQUE_SANITIZE "Build with ASan and UBSan" OFF)
option(PATRAQUE_TSAN "Build with ThreadSanitizer" OFF)
if(PATRAQUE_TSAN)
    add_compile_options(-fsanitize=thread -g)
    add_link_options(-fsanitize=thread)
elseif(PATRAQUE_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()
find_package(Threads REQUIRED)
find_package(PkgConfig)

set(FETCHCONTENT_BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.cache/deps" CACHE PATH "Where fetched sources are kept")
include(FetchContent)
FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.5.0 GIT_SHALLOW TRUE
                     SOURCE_SUBDIR no-cmake-project)
FetchContent_MakeAvailable(lvgl)

# The adapter's language: nothing of the board's or of Bluetooth in it.
add_library(patraque_obd STATIC src/obd/elm.cpp src/obd/scan.cpp src/obd/session.cpp)
target_include_directories(patraque_obd PUBLIC src/obd)
target_compile_options(patraque_obd PRIVATE -Wall -Wextra)
target_link_libraries(patraque_obd PUBLIC Threads::Threads)

add_library(patraque_bluetooth STATIC src/platform/bluetooth.cpp)
target_include_directories(patraque_bluetooth PUBLIC src/platform)
target_compile_options(patraque_bluetooth PRIVATE -Wall -Wextra)
if(CMAKE_CROSSCOMPILING)
    set(_lib "${CMAKE_SYSROOT}/usr/lib/aarch64-linux-gnu")
    target_link_libraries(patraque_bluetooth PUBLIC "${_lib}/libsystemd.so.0" Threads::Threads)
else()
    pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET "libsystemd>=247")
    target_link_libraries(patraque_bluetooth PUBLIC PkgConfig::SYSTEMD Threads::Threads)
endif()

file(GLOB_RECURSE LVGL_SOURCES "${lvgl_SOURCE_DIR}/src/*.c")
add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl SYSTEM PUBLIC "${lvgl_SOURCE_DIR}")
target_include_directories(lvgl PUBLIC src/config)
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_compile_options(lvgl PRIVATE -w)
if(CMAKE_CROSSCOMPILING)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0 APP_USE_DRM=0)
    target_include_directories(lvgl SYSTEM PUBLIC
        "${CMAKE_SYSROOT}/usr/include/freetype2" "${CMAKE_SYSROOT}/usr/include/libpng16")
    foreach(_name freetype png16 z)
        find_library(LIB_${_name} NAMES ${_name} PATHS "${_lib}" NO_DEFAULT_PATH REQUIRED NO_CMAKE_FIND_ROOT_PATH)
        target_link_libraries(lvgl PUBLIC "${LIB_${_name}}")
    endforeach()
else()
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
    pkg_check_modules(DESKTOP REQUIRED IMPORTED_TARGET sdl2 freetype2 libpng zlib)
    target_link_libraries(lvgl PUBLIC PkgConfig::DESKTOP)
endif()
target_link_libraries(lvgl PUBLIC Threads::Threads m)

add_executable(patraque
    src/app/main.cpp
    src/app/settings.cpp
    src/platform/device_status.cpp
    src/platform/linux_input.cpp
    src/platform/screenshot_service.cpp
    src/ui/arrow.cpp
    src/ui/fonts.cpp
    src/ui/shell.cpp
    src/ui/store_assets/cp0_status_ethernet.c
    src/ui/store_assets/store_status_assets.c
)
# The template's, whose PC build makes its status up.
set_source_files_properties(src/platform/device_status.cpp PROPERTIES COMPILE_OPTIONS -Wno-unused-function)
target_include_directories(patraque PRIVATE src/app src/ui src/ui/store_assets)
target_compile_definitions(patraque PRIVATE "PATRAQUE_VERSION=\"${PATRAQUE_VERSION}\"")
target_compile_options(patraque PRIVATE -Wall -Wextra)
target_link_libraries(patraque PRIVATE patraque_obd patraque_bluetooth lvgl)
if(CMAKE_CROSSCOMPILING)
    include(cmake/package.cmake)
    return()
endif()

enable_testing()
add_executable(elm_check tools/elm_check.cpp)
target_compile_options(elm_check PRIVATE -Wall -Wextra)
target_link_libraries(elm_check PRIVATE patraque_obd)
add_test(NAME elm COMMAND elm_check)
add_executable(bluetooth_check tools/bluetooth_check.cpp)
target_compile_options(bluetooth_check PRIVATE -Wall -Wextra)
target_link_libraries(bluetooth_check PRIVATE patraque_bluetooth)
find_program(DBUS_DAEMON dbus-daemon)
if(DBUS_DAEMON)
    add_test(NAME bluetooth COMMAND bluetooth_check "${DBUS_DAEMON}")
endif()
