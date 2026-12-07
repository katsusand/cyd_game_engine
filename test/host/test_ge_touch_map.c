/* ge_touch_map: raw -> screen for the real CYD config and other rotations. */

#include <stdlib.h>
#include "ge_touch_map.h"
#include "test_support.h"

static void near_target(const ge_touch_map_t *m, const uint16_t *p, int i, int32_t ex, int32_t ey)
{
    int32_t tx, ty, x, y;
    ge_touch_cal_target(&m->geom, i, &tx, &ty);
    CHECK_EQ_INT(tx, ex);
    CHECK_EQ_INT(ty, ey);
    ge_touch_map_raw(m, p[i * 2], p[i * 2 + 1], &x, &y);
    CHECK(abs(x - ex) <= 1);
    CHECK(abs(y - ey) <= 1);
}

static void test_real_cyd(void)
{
    ge_touch_geom_t g = ge_touch_geom_cyd();
    uint16_t p[TOUCH_CAL_PARAM_COUNT];
    ge_touch_map_t m;
    ge_touch_default_params(&g, p);
    CHECK_EQ_INT(p[0], 300);
    CHECK_EQ_INT(p[1], 400);
    CHECK_EQ_INT(p[3], 3900);
    CHECK_EQ_INT(p[4], 3900);
    /* rotation 1 swaps the panel, touch offset 4 only flips: the frame is 240 x 320 */
    CHECK_EQ_INT(ge_touch_cal_width(&g), 240);
    CHECK_EQ_INT(ge_touch_cal_height(&g), 320);
    CHECK(ge_touch_map_init_default(&m, &g));
    near_target(&m, p, 0, 0, 0);
    near_target(&m, p, 1, 319, 0);
    near_target(&m, p, 2, 0, 239);
    near_target(&m, p, 3, 319, 239);

    int32_t x, y;
    ge_touch_map_raw(&m, 2100, 2150, &x, &y); /* the middle of the raw range */
    CHECK(abs(x - 160) <= 1 && abs(y - 120) <= 1);

    touch_cal_affine_t ref;
    CHECK(ge_touch_reference_affine(&g, &ref));
    CHECK(touch_cal_same_orientation(&m.affine, &ref));
}

static void test_other_rotations(void)
{
    /* rotation 0, no offsets: the frame is the screen itself */
    ge_touch_geom_t g0 = { 320, 240, 0, 0, 0, 200, 3800, 300, 3700 };
    uint16_t p[TOUCH_CAL_PARAM_COUNT];
    ge_touch_map_t m;
    ge_touch_default_params(&g0, p);
    CHECK(ge_touch_map_init(&m, &g0, p));
    CHECK_EQ_INT(ge_touch_cal_width(&g0), 320);
    CHECK_EQ_INT(ge_touch_cal_height(&g0), 240);
    near_target(&m, p, 0, 0, 0);
    near_target(&m, p, 1, 0, 239);
    near_target(&m, p, 2, 319, 0);
    near_target(&m, p, 3, 319, 239);

    /* rotation 3, no touch offset: swapped frame, then swap and X mirrored; the screen is 320 wide */
    ge_touch_geom_t g3 = { 320, 240, 3, 0, 0, 300, 3900, 400, 3900 };
    ge_touch_default_params(&g3, p);
    CHECK(ge_touch_map_init(&m, &g3, p));
    CHECK_EQ_INT(ge_touch_cal_width(&g3), 240);
    CHECK_EQ_INT(ge_touch_cal_height(&g3), 320);
    near_target(&m, p, 0, 319, 0);
    near_target(&m, p, 1, 0, 0);
    near_target(&m, p, 2, 319, 239);
    near_target(&m, p, 3, 0, 239);

    /* an odd touch offset swaps the frame back */
    ge_touch_geom_t g1 = { 320, 240, 1, 0, 1, 300, 3900, 400, 3900 };
    CHECK_EQ_INT(ge_touch_cal_width(&g1), 320);
    CHECK_EQ_INT(ge_touch_cal_height(&g1), 240);

    /* a degenerate range is not a valid set */
    ge_touch_geom_t bad = { 320, 240, 1, 0, 4, 1000, 1000, 400, 3900 };
    uint16_t bp[TOUCH_CAL_PARAM_COUNT];
    ge_touch_default_params(&bad, bp);
    CHECK(!touch_cal_params_valid(bp));
}

int main(void)
{
    RUN(test_real_cyd);
    RUN(test_other_rotations);
    return g_failures == 0 ? 0 : 1;
}
