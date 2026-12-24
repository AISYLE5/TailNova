cmake_minimum_required(VERSION 3.20)
project(TailNovaLinux LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(TAILNOVA_VERSION "1.0.0" CACHE STRING "TailNova version")

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4>=4.10)
pkg_check_modules(ADW REQUIRED IMPORTED_TARGET libadwaita-1>=1.4)
pkg_check_modules(ZLIB REQUIRED IMPORTED_TARGET zlib)

pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
add_executable(tailnova-backend backend.cpp)
target_compile_definitions(tailnova-backend PRIVATE TAILNOVA_BACKEND_TOOL)
target_link_libraries(tailnova-backend PRIVATE PkgConfig::GIO)

add_library(bridge STATIC send-picker.cpp backend.cpp tray.cpp)
target_include_directories(bridge PUBLIC .)
target_compile_options(bridge PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
target_link_libraries(bridge PUBLIC PkgConfig::GTK4 PkgConfig::ADW PkgConfig::ZLIB)
# X11 permits native notification placement/stacking; Wayland intentionally
# leaves them to the compositor. No new required dependency for Wayland builds.
pkg_check_modules(X11 QUIET IMPORTED_TARGET x11)
if(X11_FOUND)
    target_compile_definitions(bridge PRIVATE TN_PROGRESS_X11)
    target_link_libraries(bridge PRIVATE PkgConfig::X11)
endif()

add_executable(TailNova main.cpp)
target_link_libraries(TailNova PRIVATE bridge)
target_compile_definitions(TailNova PRIVATE TN_VERSION="${TAILNOVA_VERSION}")

include(../common/desktop.cmake)
if(NATIVE_TESTS)
    add_executable(account-ui-test ../../tests/linux-native/account-ui.cpp)
    # This fixture uses assert() to drive and validate real widget interactions.
    target_compile_options(account-ui-test PRIVATE -UNDEBUG)
    target_link_libraries(account-ui-test PRIVATE bridge)
    add_executable(clipboard-test ../../tests/linux-native/clipboard-test.cpp)
    target_link_libraries(clipboard-test PRIVATE bridge)
endif()
