# Agent Guide

This file is for AI assistants; it is kept terse on purpose. Human docs: README.md, docs/.

## Status
- M1 (engine core + simulator) done; first device runs 2026-12-07 on one ST7789 unit: 40 MHz + DMA = 30 fps, 80 MHz + DMA = 59.2 fps at 60 Hz, 78 min soak OK. See docs/m0_benchmark.md Results. M2 (input: touch pad, touch calibration, BOOT, I2C expander) done in code 2026-12-07; device run pending (docs/ge_input.md checklist). Design: docs/design.md, milestones M0..M4.
- M2b (UART pad: STM32C011, JVS-like protocol over UART, CYD GPIO27/22) designed in docs/uart_pad.md. Physical layer decided 2026-12-13: 4-wire full-duplex RS-485 built from two 3.3 V MAX3485 per node (tx-only + rx-only; the sound board's tx is for future use, firmware never sends); a CYD-side interface board doubles as power board (USB-C 5 V to CYD and sound board, LDO 3.3 V to the pad; CN1 3.3 V unused; spec docs/interface_board.md, board designed by the sound board designer) (CYD always drives the down pair; replying nodes drive the shared up pair via DE; pad DE = USART1 hardware DE on PB6 AF4, START moves to PC15, status LED dropped). The .ioc (user-owned) and pad firmware were switched 2026-12-13; 4-wire boards not built yet, and this firmware must not go on the old TTL board (START was on PB6). PB6 no pull, DEAT/DEDT = 16. CYD side (pad_proto, cyd_pad_uart, Kconfig CYD_PAD_UART_ENABLED default n) and pad firmware (controller/stm32c011/App/pad_app.c) implemented 2026-12-08, device run pending; prioritized over the M2 I2C device run.
- M3 sound specified in docs/sound.md; synth side implemented (pico_synthesizer main, 2026-12-11), CYD side (ge_audio, cyd_pad_uart sending, asset_conv, sim sound.txt) not yet: self-made synth (sibling repo pico_synthesizer, XIAO RP2040: 8 melodic + 8 ADPCM voices) on the shared pad TX line (GPIO27) as receive-only node 0x10, MIDI bytes in JVS-like packets. Sound runs on the input task's 4 ms poll clock (sequencer in the input task, game sends commands once per tick); one synth packet (<= 32 B) right after each switch read. Sound effects (2026-12-11): predefined in the synth (command 72, up to 2 synth layers + 1 PCM), fired by one Note On on ch 16 (ch 15 = pitched); the synth steals up to 2 BGM voices from channels marked yieldable with CC 80 and restores held notes; 1 dedicated PCM voice; 64 KB ADPCM presets in firmware. CYD speaker (LEDC/DAC) dropped.

## Scope
- Sprite + tilemap 2D only. No polygons, 3D, affine. No Wi-Fi/settings/launcher stack.
- Independent of esp32_project: one-time copy of CYD platform code, no sync. Don't add game code to esp32_project.
- Don't chase hardware limits in defaults (CYD units vary): keep 40 MHz SPI, keep DMA switchable. SPI clock is a Kconfig choice (80/40/26.7/20 MHz = 80 MHz / n). See design.md "Safety Margin".

## Layout
- `components/platform/`: only place that touches hardware / ESP-IDF drivers (`cyd_lcd`, `ge_port_cyd`, `xpt2046_softspi`, `cyd_buttons_i2c`).
- `components/engine/ge_*`: pure C, no ESP-IDF headers (except `ESP_PLATFORM`-guarded `IRAM_ATTR`). Must build on host and in the simulator.
- `games/<name>`: pure C on top of `ge_core`; shared by device and simulator.
- `components/bench/m0_strip_bench`: keep it; the user will run it later. Selected via menuconfig "Game app".
- `main/`: picks the app (Kconfig `APP_M1_DEMO` / `APP_M0_STRIP_BENCH`).
- `third_party/lovyangfx_upstream` is a git submodule; don't edit, bump it.
- `controller/stm32c011/`: STM32 firmware for the UART pad. CubeMX project created by the user (CMake toolchain, LL, HSI48/4 = 12 MHz); `.ioc` is the pin source of truth. Don't regenerate it; edit generated files only inside USER CODE blocks (top `CMakeLists.txt`: "# Add user ..." slots); shares `components/platform/pad_proto` with the CYD side. App code: `App/pad_app.c` (hooked in only via USER CODE blocks in main.c / stm32c0xx_it.c). Build: `cmake --preset Release && cmake --build --preset Release` in controller/stm32c011 with arm-none-eabi-gcc on PATH (e.g. STM32CubeIDE's bundled GNU tools).

## ESP-IDF
- Pinned to ESP-IDF v5.5.6 (EIM-managed), same as esp32_project.
- `idf.py` is not on PATH. Prefer the wrappers: `./scripts/idf-build.sh`, `./scripts/idf-menuconfig.sh`, `./scripts/idf-flash-monitor.sh PORT`, `./scripts/idf-env.sh <idf.py args>`.
- Direct use: `source ~/.espressif/tools/activate_idf_v5.5.6.sh || true` (may exit non-zero; never chain with `&&` under `set -e`), then `python "$IDF_PATH/tools/idf.py" ...`.
- To try other Kconfig values without touching `sdkconfig`, build into a scratch dir: `./scripts/idf-env.sh -B DIR -D SDKCONFIG=DIR/sdkconfig -D "SDKCONFIG_DEFAULTS=$PWD/sdkconfig.defaults;EXTRA" build`.

## Verify
- Host tests: `bash test/host/run.sh` (ASan/UBSan on).
- Simulator: `cmake -S tools/sim -B tools/sim/build -G Ninja && ninja -C tools/sim/build`.
- Rendering: `tools/sim/build/cyd_game_sim --export DIR --frames ... --input TICK=BUTTONS` / `--touch TICK=X,Y|up` / `--calibrate`; compare exports byte-for-byte (`diff -r`). See docs/sim.md.
- Hardware checks are done by the user; put a device checklist in each PR.

## Docs style
- Write docs in Japanese; headings in ASCII English; identifiers as in code.
- Add short English supplements only where they remove ambiguity.
- This file is the exception: English only, terse.
