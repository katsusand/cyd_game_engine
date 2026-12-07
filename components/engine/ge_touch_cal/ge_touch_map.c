#include "ge_touch_map.h"

#include <stddef.h>

static uint8_t rotation_compose(uint8_t base, uint8_t offset)
{
    return (uint8_t)(((base + offset) & 3U) | ((base & 4U) ^ (offset & 4U)));
}

static uint8_t display_internal_rotation(const ge_touch_geom_t *g)
{
    return rotation_compose(g->lcd_rotation, g->lcd_offset_rotation);
}

static uint8_t touch_runtime_rotation(const ge_touch_geom_t *g)
{
    return rotation_compose(display_internal_rotation(g), g->touch_offset_rotation);
}

static void calibration_size(const ge_touch_geom_t *g, int32_t *out_w, int32_t *out_h)
{
    int32_t width = g->width;
    int32_t height = g->height;

    if ((display_internal_rotation(g) & 1U) != 0U) {
        int32_t tmp = width;
        width = height;
        height = tmp;
    }
    if ((g->touch_offset_rotation & 1U) != 0U) {
        int32_t tmp = width;
        width = height;
        height = tmp;
    }
    *out_w = width;
    *out_h = height;
}

int32_t ge_touch_cal_width(const ge_touch_geom_t *geom)
{
    int32_t w, h;
    calibration_size(geom, &w, &h);
    return w;
}

int32_t ge_touch_cal_height(const ge_touch_geom_t *geom)
{
    int32_t w, h;
    calibration_size(geom, &w, &h);
    return h;
}

static void apply_runtime_rotation(const ge_touch_geom_t *g, int32_t *x, int32_t *y)
{
    int32_t tx = *x;
    int32_t ty = *y;
    uint8_t rotation = touch_runtime_rotation(g);
    bool vflip = ((1U << rotation) & 0x96U) != 0U;

    if (rotation != 0U) {
        if ((rotation & 1U) != 0U) {
            int32_t tmp = tx;
            tx = ty;
            ty = tmp;
        }
        if ((rotation & 2U) != 0U) {
            tx = (g->width - 1) - tx;
        }
        if (vflip) {
            ty = (g->height - 1) - ty;
        }
    }
    *x = tx;
    *y = ty;
}

void ge_touch_cal_target(const ge_touch_geom_t *geom, int index, int32_t *x, int32_t *y)
{
    int32_t tx = (index & 2) ? (ge_touch_cal_width(geom) - 1) : 0;
    int32_t ty = (index & 1) ? (ge_touch_cal_height(geom) - 1) : 0;

    apply_runtime_rotation(geom, &tx, &ty);
    if (x != NULL) {
        *x = tx;
    }
    if (y != NULL) {
        *y = ty;
    }
}

void ge_touch_default_params(const ge_touch_geom_t *geom, uint16_t params[TOUCH_CAL_PARAM_COUNT])
{
    params[0] = geom->x_min;
    params[1] = geom->y_min;
    params[2] = geom->x_min;
    params[3] = geom->y_max;
    params[4] = geom->x_max;
    params[5] = geom->y_min;
    params[6] = geom->x_max;
    params[7] = geom->y_max;
}

ge_touch_geom_t ge_touch_geom_cyd(void)
{
    return (ge_touch_geom_t){
        .width = 320, .height = 240,
        .lcd_rotation = 1, .lcd_offset_rotation = 0, .touch_offset_rotation = 4,
        .x_min = 300, .x_max = 3900, .y_min = 400, .y_max = 3900,
    };
}

bool ge_touch_reference_affine(const ge_touch_geom_t *geom, touch_cal_affine_t *out)
{
    uint16_t defaults[TOUCH_CAL_PARAM_COUNT];
    ge_touch_default_params(geom, defaults);
    return touch_cal_solve(defaults, ge_touch_cal_width(geom), ge_touch_cal_height(geom), out);
}

bool ge_touch_map_init(ge_touch_map_t *map, const ge_touch_geom_t *geom, const uint16_t params[TOUCH_CAL_PARAM_COUNT])
{
    map->geom = *geom;
    return touch_cal_solve(params, ge_touch_cal_width(geom), ge_touch_cal_height(geom), &map->affine);
}

bool ge_touch_map_init_default(ge_touch_map_t *map, const ge_touch_geom_t *geom)
{
    uint16_t defaults[TOUCH_CAL_PARAM_COUNT];
    ge_touch_default_params(geom, defaults);
    return ge_touch_map_init(map, geom, defaults);
}

void ge_touch_map_raw(const ge_touch_map_t *map, int32_t raw_x, int32_t raw_y, int32_t *x, int32_t *y)
{
    int32_t tx = 0;
    int32_t ty = 0;
    touch_cal_map(&map->affine, raw_x, raw_y, &tx, &ty);
    apply_runtime_rotation(&map->geom, &tx, &ty);
    if (x != NULL) {
        *x = tx;
    }
    if (y != NULL) {
        *y = ty;
    }
}
