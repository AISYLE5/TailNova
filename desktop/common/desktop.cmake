# Both native front ends display the same app version as the release packages.
set(tn_version_file "${CMAKE_CURRENT_LIST_DIR}/../../android/module/module.prop")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tn_version_file}")
file(STRINGS "${tn_version_file}" tn_version_line REGEX "^version=[0-9]+[.][0-9]+[.][0-9]+$")
if(NOT tn_version_line MATCHES "^version=((0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*))$")
    message(FATAL_ERROR "Invalid TailNova application version")
endif()
set(tn_app_version "${CMAKE_MATCH_1}")
# Use an application version representable by all targets, including PE resources.
string(REPLACE "." ";" tn_version_parts "${tn_app_version}")
foreach(part IN LISTS tn_version_parts)
    if(part GREATER 65535)
        message(FATAL_ERROR "TailNova version exceeds Windows VERSIONINFO range")
    endif()
endforeach()
target_compile_definitions(bridge PUBLIC TN_APP_VERSION="${tn_app_version}")
if(WIN32)
    # PE resource and GUI must use the same version rather than separate pins.
    string(REPLACE "." "," tn_file_version "${tn_app_version}")
    # A configured header avoids differences in string-valued -D quoting
    # between windres, LLVM windres and the MSVC resource compiler.
    set(tn_version_header "${CMAKE_CURRENT_BINARY_DIR}/tailnova-version.rc.h")
    file(CONFIGURE OUTPUT "${tn_version_header}"
        CONTENT [=[#define TN_FILE_VERSION @tn_file_version@,0
#define TN_FILE_VERSION_TEXT "@tn_app_version@.0"
]=] @ONLY)
    target_include_directories(TailNova PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    set_property(SOURCE native.rc APPEND PROPERTY OBJECT_DEPENDS "${tn_version_header}")
endif()

# Shared Taildrive policy resources for the desktop clients.
set(tn_raw "${CMAKE_CURRENT_LIST_DIR}/taildrive")
foreach(kind IN ITEMS node grant context)
    set(src "${tn_raw}/taildrive_${kind}.txt")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
    file(READ "${src}" tn_${kind})
    string(REGEX REPLACE "[\r\n]+$" "" tn_${kind} "${tn_${kind}}")
endforeach()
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
    progress-window.cpp
    socket.cpp
    receiver.cpp
    queue.cpp
    clipboard.cpp
    core.cpp
    ui.cpp
    shortcuts.cpp
    app.cpp)

target_sources(bridge PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/ui.cpp
    ${CMAKE_CURRENT_LIST_DIR}/status.cpp
    ${CMAKE_CURRENT_LIST_DIR}/protocol.cpp
    ${CMAKE_CURRENT_LIST_DIR}/files.cpp
    ${CMAKE_CURRENT_LIST_DIR}/drive.cpp
    ${CMAKE_CURRENT_LIST_DIR}/progress.cpp
    ${CMAKE_CURRENT_LIST_DIR}/zip.cpp)

option(NATIVE_TESTS "Build native tests" OFF)
if(NATIVE_TESTS)
    get_filename_component(platform "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    set(tn_test_root "${CMAKE_CURRENT_LIST_DIR}/../../tests/desktop")
    add_executable(native-tests "${tn_test_root}/${platform}/tests.cpp")
    target_link_libraries(native-tests PRIVATE bridge)
    add_executable(native-integration "${tn_test_root}/${platform}/integration.cpp")
    target_link_libraries(native-integration PRIVATE bridge)
    add_executable(drive-test "${tn_test_root}/common/drive-test.cpp")
    target_link_libraries(drive-test PRIVATE bridge)
    add_executable(desktop-transfer "${tn_test_root}/common/desktop-transfer.cpp")
    target_link_libraries(desktop-transfer PRIVATE bridge)
endif()
