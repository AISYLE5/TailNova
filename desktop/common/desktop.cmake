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
