#pragma once

/*
 * M1 demo: two parallax tile layers, 24 bouncing sprites (some behind BG1),
 * an 8bpp player sprite moved with the arrow buttons, and a text HUD.
 * START pushes a pause scene; START again pops it.
 *
 * Input: the arrow buttons, or the on-screen touch pad (a D-pad at the
 * bottom left with diagonals, and a START zone over the "START: PAUSE"
 * text). The pad is registered with ge_engine_set_touchpad().
 *
 * Pure C on top of ge_core; all assets are generated at start-up, so the
 * device and the simulator run exactly the same code.
 */

#include "ge_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* setup + ge_engine_start() of the play scene. */
void m1_demo_start(ge_engine_t *engine);

/*
 * For starting the demo some other way (e.g. after the touch calibration):
 * m1_demo_setup() resets the demo's state; then
 * start or replace to m1_demo_scene(). Its enter() builds the whole picture
 * (ge_gfx_init, palette, layers, sprites) and registers the touch pad, so whatever scene came before
 * may have left in gfx is cleared.
 */
void m1_demo_setup(ge_engine_t *engine);
const ge_scene_t *m1_demo_scene(void);

#ifdef __cplusplus
}
#endif
