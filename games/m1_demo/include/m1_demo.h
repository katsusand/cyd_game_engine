#pragma once

/*
 * M1 demo: two parallax tile layers, 24 bouncing sprites (some behind BG1),
 * an 8bpp player sprite moved with the arrow buttons, and a text HUD.
 * START pushes a pause scene; START again pops it.
 *
 * Pure C on top of ge_core; all assets are generated at start-up, so the
 * device and the simulator run exactly the same code.
 */

#include "ge_core.h"

#ifdef __cplusplus
extern "C" {
#endif

void m1_demo_start(ge_engine_t *engine);

#ifdef __cplusplus
}
#endif
