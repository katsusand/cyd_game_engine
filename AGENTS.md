# Agent Guide

This file is for AI assistants; it is kept terse on purpose. Human docs: README.md, docs/.

## Status
- M0 in progress. Design: docs/design.md. Follow its milestones (M0..M4).

## Scope
- Sprite + tilemap 2D only. No polygons, 3D, affine. No Wi-Fi/settings/launcher stack.
- Independent of esp32_project: one-time copy of CYD platform code, no sync. Don't add game code to esp32_project.

## Layout
- `components/platform/`: only place that touches hardware / ESP-IDF drivers.
- `components/engine/ge_*`: no driver headers; `ge_gfx` must build on host and in the simulator.
- `third_party/lovyangfx_upstream` is a git submodule; don't edit, bump it.

## ESP-IDF
- Pinned to ESP-IDF v5.5.6 (EIM-managed), same as esp32_project.
- `idf.py` is not on PATH. Prefer the wrappers (copied from esp32_project): `./scripts/idf-build.sh`, `./scripts/idf-menuconfig.sh`, `./scripts/idf-flash-monitor.sh PORT`, `./scripts/idf-env.sh <idf.py args>`.
- Direct use: `source ~/.espressif/tools/activate_idf_v5.5.6.sh || true` (may exit non-zero; never chain with `&&` under `set -e`), then `python "$IDF_PATH/tools/idf.py" ...`.
- `main/` is currently the M0 strip benchmark (docs/m0_benchmark.md).

## Verify (planned)
- Host tests: `test/host/`.
- Rendering: `tools/sim --export DIR`; compare PNGs byte-for-byte.
- Hardware checks are done by the user; put a device checklist in each PR.

## Docs style
- Write docs in Japanese; headings in ASCII English; identifiers as in code.
- Add short English supplements only where they remove ambiguity.
- This file is the exception: English only, terse.
