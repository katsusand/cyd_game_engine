#pragma once

/*
 * Raw XPT2046 -> screen mapping. Same semantics as esp32_project
 * components/platform/cyd_input/cyd_input.c (rotation compose, calibration
 * frame, runtime rotation/flip), with Kconfig replaced by ge_touch_geom_t.
 *
 * Pipeline: raw -> affine (touch calibration frame) -> runtime rotation/flip
 * -> screen pixel. The calibration frame is the panel size, swapped when the
 * display's internal rotation is odd, and swapped again when
 * touch_offset_rotation is odd. Corner i of the frame (touch_cal_target
 * order): bit 1 = right edge, bit 0 = bottom edge.
 *
 * Pure C; no ESP-IDF.
 */

#include <stdbool.h>
#include <stdint.h>
#include "touch_calibration_logic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* CONFIG_CYD_DISPLAY_WIDTH/HEIGHT, 320 x 240 in esp32_project. Also the
       size the runtime rotation flips against. */
    int16_t width, height;
    uint8_t lcd_rotation;           /* CONFIG_CYD_DISPLAY_ROTATION, 0..7 */
    uint8_t lcd_offset_rotation;    /* CONFIG_CYD_DISPLAY_OFFSET_ROTATION */
    uint8_t touch_offset_rotation;  /* CONFIG_CYD_TOUCH_OFFSET_ROTATION */
    uint16_t x_min, x_max, y_min, y_max;  /* default raw range, CONFIG_CYD_TOUCH_*_MIN/MAX */
} ge_touch_geom_t;

/* esp32_project's real CYD: 320x240, rotation 1, display offset 0, touch offset 4, x 300..3900, y 400..3900. */
ge_touch_geom_t ge_touch_geom_cyd(void);

/* Corners of the default raw range, in touch_cal corner order: {x0,y0,...,x3,y3}. */
void ge_touch_default_params(const ge_touch_geom_t *geom, uint16_t params[TOUCH_CAL_PARAM_COUNT]);

int32_t ge_touch_cal_width(const ge_touch_geom_t *geom);
int32_t ge_touch_cal_height(const ge_touch_geom_t *geom);

/* Where calibration corner `index` (0..3) appears on screen. */
void ge_touch_cal_target(const ge_touch_geom_t *geom, int index, int32_t *x, int32_t *y);

/* Affine of the default range (the expected orientation). False when it does not solve. */
bool ge_touch_reference_affine(const ge_touch_geom_t *geom, touch_cal_affine_t *out);

typedef struct {
    ge_touch_geom_t geom;
    touch_cal_affine_t affine;
} ge_touch_map_t;

/* Builds the mapper from a calibration set (default_params or a saved/new set). False when singular. */
bool ge_touch_map_init(ge_touch_map_t *map, const ge_touch_geom_t *geom, const uint16_t params[TOUCH_CAL_PARAM_COUNT]);

/* Same, with the identity-free default range. */
bool ge_touch_map_init_default(ge_touch_map_t *map, const ge_touch_geom_t *geom);

/* raw -> affine -> runtime rotation: screen pixel. */
void ge_touch_map_raw(const ge_touch_map_t *map, int32_t raw_x, int32_t raw_y, int32_t *x, int32_t *y);

#ifdef __cplusplus
}
#endif
