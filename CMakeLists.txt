cmake_minimum_required(VERSION 3.22)

set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components/bench"
    "${CMAKE_CURRENT_LIST_DIR}/components/engine"
    "${CMAKE_CURRENT_LIST_DIR}/components/platform"
    "${CMAKE_CURRENT_LIST_DIR}/components/support"
    "${CMAKE_CURRENT_LIST_DIR}/games")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Build only main and what it depends on.
idf_build_set_property(MINIMAL_BUILD ON)

if(DEFINED ENV{DEV} AND NOT "$ENV{DEV}" STREQUAL "" AND NOT "$ENV{DEV}" STREQUAL "0")
    add_compile_definitions(APP_DEV=1)
endif()

project(cyd_game_engine)
