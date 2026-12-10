#!/usr/bin/env bash
#
# Host-side tests: the engine's own sources (pure C) compiled for the Mac.
# Layout follows esp32_project/test/host/run.sh.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
CC="${CC:-cc}"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I"${SCRIPT_DIR}")
ENGINE="${PROJECT_ROOT}/components/engine"

mkdir -p "${BUILD_DIR}"

status=0

run_case() {
    local name="$1"
    shift
    echo "--- ${name}"
    if "$@"; then
        echo "--- ${name}: PASS"
    else
        echo "--- ${name}: FAIL"
        status=1
    fi
    echo
}

# ge_gfx: compositor output pixel by pixel, and the dirty-strip decisions
"${CC}" "${CFLAGS[@]}" -I"${ENGINE}/ge_gfx/include" \
    "${ENGINE}/ge_gfx/ge_gfx.c" "${SCRIPT_DIR}/test_ge_gfx.c" \
    -o "${BUILD_DIR}/test_ge_gfx"
run_case "ge_gfx compositor" "${BUILD_DIR}/test_ge_gfx"

# ge_core: fixed-step timing against a fake clock, input edges, scene stack
"${CC}" "${CFLAGS[@]}" -I"${ENGINE}/ge_gfx/include" -I"${ENGINE}/ge_core/include" \
    "${ENGINE}/ge_gfx/ge_gfx.c" "${ENGINE}/ge_core/ge_core.c" "${SCRIPT_DIR}/test_ge_core.c" \
    -o "${BUILD_DIR}/test_ge_core"
run_case "ge_core loop" "${BUILD_DIR}/test_ge_core"

# ge_font: glyph pixels through the compositor
"${CC}" "${CFLAGS[@]}" -I"${ENGINE}/ge_gfx/include" -I"${ENGINE}/ge_font/include" \
    "${ENGINE}/ge_gfx/ge_gfx.c" "${ENGINE}/ge_font/ge_font.c" "${SCRIPT_DIR}/test_ge_font.c" \
    -o "${BUILD_DIR}/test_ge_font"
run_case "ge_font" "${BUILD_DIR}/test_ge_font"

TOUCH_CAL="${ENGINE}/ge_touch_cal"

# ge_touch_cal: calibration math and checks (copied from esp32_project)
"${CC}" "${CFLAGS[@]}" -I"${TOUCH_CAL}/include" \
    "${TOUCH_CAL}/touch_calibration_logic.c" "${SCRIPT_DIR}/test_touch_calibration_logic.c" \
    -o "${BUILD_DIR}/test_touch_calibration_logic"
run_case "touch calibration logic" "${BUILD_DIR}/test_touch_calibration_logic"

# ge_touch_cal: raw -> screen mapping
"${CC}" "${CFLAGS[@]}" -I"${TOUCH_CAL}/include" \
    "${TOUCH_CAL}/touch_calibration_logic.c" "${TOUCH_CAL}/ge_touch_map.c" "${SCRIPT_DIR}/test_ge_touch_map.c" \
    -o "${BUILD_DIR}/test_ge_touch_map"
run_case "ge_touch_map" "${BUILD_DIR}/test_ge_touch_map"

# ge_touch_cal: the calibration scene end to end
"${CC}" "${CFLAGS[@]}" -I"${ENGINE}/ge_gfx/include" -I"${ENGINE}/ge_core/include" \
    -I"${ENGINE}/ge_font/include" -I"${TOUCH_CAL}/include" \
    "${ENGINE}/ge_gfx/ge_gfx.c" "${ENGINE}/ge_core/ge_core.c" "${ENGINE}/ge_font/ge_font.c" \
    "${TOUCH_CAL}/touch_calibration_logic.c" "${TOUCH_CAL}/ge_touch_map.c" \
    "${TOUCH_CAL}/ge_touch_cal_scene.c" "${SCRIPT_DIR}/test_ge_touch_cal_scene.c" \
    -o "${BUILD_DIR}/test_ge_touch_cal_scene"
run_case "ge_touch_cal scene" "${BUILD_DIR}/test_ge_touch_cal_scene"

PLAT="${PROJECT_ROOT}/components/platform"

# cyd_buttons_i2c: I2C expander init/read descriptors and decode
"${CC}" "${CFLAGS[@]}" -I"${PLAT}/cyd_buttons_i2c/include" \
    "${PLAT}/cyd_buttons_i2c/cyd_buttons_i2c_logic.c" "${SCRIPT_DIR}/test_cyd_buttons_i2c_logic.c" \
    -o "${BUILD_DIR}/test_cyd_buttons_i2c_logic"
run_case "cyd_buttons_i2c logic" "${BUILD_DIR}/test_cyd_buttons_i2c_logic"

# pad_proto: UART pad packet codec, button map, host parsers, pad command handling
"${CC}" "${CFLAGS[@]}" -I"${PLAT}/pad_proto/include" \
    -I"${ENGINE}/ge_gfx/include" -I"${ENGINE}/ge_core/include" \
    "${PLAT}/pad_proto/pad_proto.c" "${SCRIPT_DIR}/test_pad_proto.c" \
    -o "${BUILD_DIR}/test_pad_proto"
run_case "pad_proto" "${BUILD_DIR}/test_pad_proto"

# cyd_pad_uart: shared state, connect/disconnect, retry timing, counters
"${CC}" "${CFLAGS[@]}" -I"${PLAT}/cyd_pad_uart/include" -I"${PLAT}/pad_proto/include" \
    -I"${ENGINE}/ge_gfx/include" -I"${ENGINE}/ge_core/include" \
    "${PLAT}/pad_proto/pad_proto.c" "${PLAT}/cyd_pad_uart/cyd_pad_uart_logic.c" \
    "${SCRIPT_DIR}/test_cyd_pad_uart_logic.c" \
    -o "${BUILD_DIR}/test_cyd_pad_uart_logic"
run_case "cyd_pad_uart logic" "${BUILD_DIR}/test_cyd_pad_uart_logic"

exit "${status}"
