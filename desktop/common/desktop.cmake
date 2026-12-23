# Both native front ends display the same app version as the release packages.
set(tn_version_file "${CMAKE_CURRENT_LIST_DIR}/../../android/module/module.prop")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tn_version_file}")
file(STRINGS "${tn_version_file}" tn_version_line REGEX "^version=[0-9]+[.][0-9]+[.][0-9]+$")
if(NOT tn_version_line MATCHES "^version=([0-9]+[.][0-9]+[.][0-9]+)$")
    message(FATAL_ERROR "Invalid TailNova application version")
endif()
target_compile_definitions(bridge PRIVATE TN_APP_VERSION="${CMAKE_MATCH_1}")

# Embed the same offline guide that Android reads as a localized raw resource.
set(tn_res "${CMAKE_CURRENT_LIST_DIR}/../../android/app/src/main/res")
set(tn_en "${tn_res}/raw/taildrive_setup.md")
set(tn_zh "${tn_res}/raw-b+zh+Hans/taildrive_setup.md")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tn_en}" "${tn_zh}")
file(READ "${tn_en}" tn_en_text)
file(READ "${tn_zh}" tn_zh_text)
configure_file("${CMAKE_CURRENT_LIST_DIR}/taildrive-tutorial.hpp.in" "${CMAKE_CURRENT_BINARY_DIR}/taildrive-tutorial.hpp" @ONLY)
target_include_directories(bridge PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Same-role platform implementations have the same filenames in both directories.
# Keep this list shared; list OS-only additions in the platform CMakeLists.txt.
target_sources(bridge PRIVATE
    runtime.cpp
    localapi.cpp
    archive.cpp
    process.cpp
    platform.cpp
    transport.cpp
    socket.cpp
    receiver.cpp
    queue.cpp
    clipboard.cpp
    core.cpp
    ui.cpp
    shortcuts.cpp
    tray.cpp
    app.cpp)

target_sources(bridge PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/ui.cpp
    ${CMAKE_CURRENT_LIST_DIR}/status.cpp
    ${CMAKE_CURRENT_LIST_DIR}/protocol.cpp
    ${CMAKE_CURRENT_LIST_DIR}/files.cpp
    ${CMAKE_CURRENT_LIST_DIR}/zip.cpp)

option(NATIVE_TESTS "Build native tests" OFF)
if(NATIVE_TESTS)
    get_filename_component(platform "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    add_executable(native-tests ../../tests/${platform}-native/tests.cpp)
    target_link_libraries(native-tests PRIVATE bridge)
    add_executable(native-integration ../../tests/${platform}-native/integration.cpp)
    target_link_libraries(native-integration PRIVATE bridge)
    add_executable(desktop-transfer ../../tests/desktop-transfer.cpp)
    target_link_libraries(desktop-transfer PRIVATE bridge)
endif()
