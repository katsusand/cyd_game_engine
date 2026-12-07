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

exit "${status}"
