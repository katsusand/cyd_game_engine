# Desktop simulator: runs the engine and a game on a Mac. See docs/sim.md.
#
# The engine (ge_gfx, ge_core) and the game are the same sources the device
# builds; only the platform (clock, input, where strips go) is replaced.
cmake_minimum_required(VERSION 3.16)
project(cyd_game_sim C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
set(LGFX_SRC "${REPO_ROOT}/third_party/lovyangfx_upstream/src")
set(ENGINE "${REPO_ROOT}/components/engine")

find_package(SDL2 REQUIRED)

# LovyanGFX with the SDL panel, as in esp32_project/tools/cyd_sim.
# lgfx_fonts.cpp defines every built-in face, so the efont and IPA tables are
# linked too. They compile slowly once; incremental builds skip them.
file(GLOB LGFX_SRCS CONFIGURE_DEPENDS
     "${LGFX_SRC}/lgfx/Fonts/efont/*.c"
     "${LGFX_SRC}/lgfx/Fonts/IPA/*.c"
     "${LGFX_SRC}/lgfx/utility/*.c"
     "${LGFX_SRC}/lgfx/v1/*.cpp")
add_library(lgfx_sdl STATIC ${LGFX_SRCS})
target_include_directories(lgfx_sdl SYSTEM PUBLIC "${LGFX_SRC}")
target_compile_definitions(lgfx_sdl PUBLIC LGFX_SDL)
target_compile_options(lgfx_sdl PRIVATE -w)
target_link_libraries(lgfx_sdl PUBLIC SDL2::SDL2)

add_executable(cyd_game_sim
    sim_main.cpp
    "${ENGINE}/ge_gfx/ge_gfx.c"
    "${ENGINE}/ge_core/ge_core.c"
    "${ENGINE}/ge_font/ge_font.c"
    "${ENGINE}/ge_touch_cal/ge_touch_map.c"
    "${ENGINE}/ge_touch_cal/ge_touch_cal_scene.c"
    "${ENGINE}/ge_touch_cal/touch_calibration_logic.c"
    "${REPO_ROOT}/games/m1_demo/m1_demo.c")
target_include_directories(cyd_game_sim PRIVATE
    "${ENGINE}/ge_gfx/include"
    "${ENGINE}/ge_core/include"
    "${ENGINE}/ge_font/include"
    "${ENGINE}/ge_touch_cal/include"
    "${REPO_ROOT}/games/m1_demo/include")
target_compile_options(cyd_game_sim PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Werror>
    $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Werror -Wno-missing-field-initializers -Wno-c99-designator>)
target_link_libraries(cyd_game_sim PRIVATE lgfx_sdl)
