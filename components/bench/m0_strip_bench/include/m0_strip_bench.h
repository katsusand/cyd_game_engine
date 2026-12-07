#pragma once

/*
 * M0 strip benchmark (docs/m0_benchmark.md). Initialises the LCD and BOOT
 * button itself and never returns. Run it from the game task on core 1.
 */
void m0_strip_bench_run(void);
