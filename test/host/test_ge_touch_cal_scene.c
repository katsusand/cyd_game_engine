/* ge_touch_cal_scene end to end with fake raw input, through ge_engine_tick. */

#include <stdlib.h>
#include <string.h>
#include "ge_touch_cal_scene.h"
#include "test_support.h"

#define HZ 30
#define NOTICE_TICKS (GE_TOUCH_CAL_NOTICE_MS * HZ / 1000)
#define CONFIRM_TICKS (GE_TOUCH_CAL_CONFIRM_TIMEOUT_MS * HZ / 1000)

static ge_engine_t engine;
static ge_touch_cal_scene_t cal;
static ge_pixel_t strip[GE_STRIP_PIXELS];

static int saves;
static uint16_t saved[TOUCH_CAL_PARAM_COUNT];

static void on_save(void *ctx, const uint16_t params[TOUCH_CAL_PARAM_COUNT])
{
    CHECK(ctx == &saves);
    ++saves;
    memcpy(saved, params, sizeof(saved));
}

static const ge_scene_t next_scene = { .name = "next" };

static ge_touch_geom_t geom;
static uint16_t P[TOUCH_CAL_PARAM_COUNT]; /* default raw corners */

/* settle: one tick without a finger first (the scene skips a touch on its very first tick). */
static void setup_raw(bool check_orientation, bool settle)
{
    saves = 0;
    memset(saved, 0, sizeof(saved));
    geom = ge_touch_geom_cyd();
    ge_touch_default_params(&geom, P);
    ge_engine_init(&engine, NULL, NULL, NULL, HZ);
    ge_touch_cal_config_t cfg = {
        .geom = geom, .check_orientation = check_orientation, .save = on_save, .save_ctx = &saves,
        .next = &next_scene,
    };
    ge_touch_cal_scene_init(&cal, &cfg);
    ge_engine_start(&engine, &cal.scene);
    if (settle) {
        ge_raw_input_t none = { 0 };
        ge_engine_tick(&engine, &none);
    }
}

static void setup(bool check_orientation)
{
    setup_raw(check_orientation, true);
}


static void tick(bool touching, int rx, int ry)
{
    ge_raw_input_t raw = { .touching = touching, .touch_raw_x = (int16_t)rx, .touch_raw_y = (int16_t)ry };
    ge_engine_tick(&engine, &raw);
}

static void idle(int n)
{
    for (int i = 0; i < n; ++i) {
        tick(false, 0, 0);
    }
}

/* 3 ticks at raw +-d around (rx, ry) so the average is exactly (rx, ry), then a release. */
static void tap(int rx, int ry, int d)
{
    tick(true, rx - d, ry - d);
    tick(true, rx, ry);
    tick(true, rx + d, ry + d);
    tick(false, 0, 0);
}

static void tap_corner(const uint16_t *set, int i)
{
    tap(set[i * 2], set[i * 2 + 1], 10);
}

static void tap_round(const uint16_t *set)
{
    for (int i = 0; i < 4; ++i) {
        tap_corner(set, i);
    }
}

/* Any raw point that the candidate maps near screen (sx, sy). */
static void raw_for_screen(const ge_touch_map_t *m, int sx, int sy, int *rx, int *ry)
{
    int best = 1 << 30;
    for (int y = 0; y < 4096; y += 8) {
        for (int x = 0; x < 4096; x += 8) {
            int32_t mx, my;
            ge_touch_map_raw(m, x, y, &mx, &my);
            int d = abs(mx - sx) + abs(my - sy);
            if (d < best) {
                best = d;
                *rx = x;
                *ry = y;
            }
        }
    }
    CHECK(best <= 4);
}

static void tap_button(const ge_touch_map_t *m, const touch_cal_rect_t *r)
{
    int rx = 0, ry = 0;
    raw_for_screen(m, r->x + r->w / 2, r->y + r->h / 2, &rx, &ry);
    tap(rx, ry, 0);
}

static void render_all(void)
{
    ge_gfx_begin_frame(&engine.gfx);
    for (int s = 0; s < GE_STRIP_COUNT; ++s) {
        ge_gfx_render_strip(&engine.gfx, s, strip);
    }
}

static int text_cells(void)
{
    int n = 0;
    for (int i = 0; i < GE_TOUCH_CAL_TEXT_W * GE_TOUCH_CAL_TEXT_H; ++i) {
        n += (cal.text_map_[i] & GE_TILE_INDEX_MASK) != 0;
    }
    return n;
}

/* Two good rounds (the second slightly different, as in a real hand) -> CONFIRM, with the expected average. */
static uint16_t second[TOUCH_CAL_PARAM_COUNT];
static uint16_t avg[TOUCH_CAL_PARAM_COUNT];

static void make_sets(void)
{
    memcpy(second, P, sizeof(second));
    second[0] += 100;
    second[3] -= 100;
    second[6] -= 100;
    memcpy(avg, P, sizeof(avg));
    avg[0] = 350;
    avg[3] = 3850;
    avg[6] = 3850;
}

static void reach_confirm(void)
{
    make_sets();
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_COLLECT);
    tap_round(P);
    CHECK_EQ_INT(cal.round, 1);
    CHECK_EQ_INT(cal.point, 0);
    tap_round(second);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_CONFIRM);
    CHECK_EQ_INT(cal.last_check, TOUCH_CAL_CHECK_OK);
}

static void test_flow_save(void)
{
    setup(true);
    make_sets();
    render_all();
    CHECK(text_cells() > 0);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_COLLECT);
    CHECK(engine.gfx.sprites[0].flags & GE_SPRITE_VISIBLE);

    /* the marker follows the targets: corner 1 is the top right of the screen */
    tap_corner(P, 0);
    CHECK_EQ_INT(cal.point, 1);
    CHECK_EQ_INT(engine.gfx.sprites[0].x, 319 - 8);
    CHECK_EQ_INT(engine.gfx.sprites[0].y, 0 - 8);
    render_all(); /* a marker partly off screen must render safely */

    tap_corner(P, 1);
    tap_corner(P, 2);
    tap_corner(P, 3);
    CHECK_EQ_INT(cal.round, 1);
    tap_round(second);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_CONFIRM);
    CHECK_EQ_INT(saves, 0);
    render_all();
    CHECK(!(engine.gfx.sprites[0].flags & GE_SPRITE_VISIBLE));

    /* the dialog is hit-tested through the new candidate */
    ge_touch_map_t cand;
    CHECK(ge_touch_map_init(&cand, &geom, avg));
    CHECK_EQ_INT(memcmp(cal.params, avg, sizeof(avg)), 0);
    tap_button(&cand, &cal.save_rect);
    CHECK_EQ_INT(saves, 1);
    CHECK_EQ_INT(memcmp(saved, avg, sizeof(avg)), 0);
    CHECK(ge_engine_top(&engine) == &next_scene);
}

static void test_mismatch_restarts(void)
{
    setup(true);
    tap_round(P);
    uint16_t far[TOUCH_CAL_PARAM_COUNT];
    memcpy(far, P, sizeof(far));
    far[4] -= 400; /* about 36 px off */
    tap_round(far);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_NOTICE);
    CHECK_EQ_INT(cal.last_check, TOUCH_CAL_CHECK_MISMATCH);
    CHECK(strcmp(cal.notice, "MISMATCH") == 0);
    render_all();
    idle(NOTICE_TICKS - 2);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_NOTICE);
    idle(2);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_COLLECT);
    CHECK_EQ_INT(cal.round, 0);
    CHECK_EQ_INT(cal.point, 0);
    CHECK_EQ_INT(saves, 0);
}

static void test_orientation_and_invalid(void)
{
    setup(true);
    /* corners tapped left <-> right mirrored: valid, but the wrong way round */
    const uint16_t mirrored[TOUCH_CAL_PARAM_COUNT] = { P[4], P[5], P[6], P[7], P[0], P[1], P[2], P[3] };
    tap_round(mirrored);
    tap_round(mirrored);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_NOTICE);
    CHECK_EQ_INT(cal.last_check, TOUCH_CAL_CHECK_ORIENTATION);
    CHECK(strcmp(cal.notice, "ORIENTATION") == 0);

    /* with the check off the same taps are accepted */
    setup(false);
    tap_round(mirrored);
    tap_round(mirrored);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_CONFIRM);

    setup(true);
    const uint16_t same[TOUCH_CAL_PARAM_COUNT] = { 2000, 2000, 2000, 2000, 2000, 2000, 2000, 2000 };
    tap_round(same);
    tap_round(same);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_NOTICE);
    CHECK_EQ_INT(cal.last_check, TOUCH_CAL_CHECK_INVALID);
    CHECK(strcmp(cal.notice, "INVALID") == 0);
}

static void test_retry(void)
{
    setup(true);
    reach_confirm();
    ge_touch_map_t cand;
    CHECK(ge_touch_map_init(&cand, &geom, avg));
    tap_button(&cand, &cal.retry_rect);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_COLLECT);
    CHECK_EQ_INT(cal.round, 0);
    CHECK_EQ_INT(cal.point, 0);
    CHECK_EQ_INT(saves, 0);
    CHECK(ge_engine_top(&engine) == &cal.scene);
}

static void test_confirm_ignores_misses_and_times_out(void)
{
    setup(true);
    reach_confirm();
    ge_touch_map_t cand;
    CHECK(ge_touch_map_init(&cand, &geom, avg));

    int rx = 0, ry = 0;
    raw_for_screen(&cand, 160, 40, &rx, &ry); /* between title and buttons */
    tap(rx, ry, 0);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_CONFIRM);
    tap(rx, ry, 0);
    CHECK_EQ_INT(saves, 0);
    int sx = 0, sy = 0;
    raw_for_screen(&cand, cal.save_rect.x + 10, cal.save_rect.y + 10, &sx, &sy);
    tick(true, sx, sy); /* a 2-tick brush on SAVE is not a tap */
    tick(true, sx, sy);
    tick(false, 0, 0);
    CHECK_EQ_INT(saves, 0);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_CONFIRM);

    /* the clock runs from the dialog, taps do not extend it */
    idle(CONFIRM_TICKS - 12);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_CONFIRM);
    idle(20);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_NOTICE);
    CHECK(strcmp(cal.notice, "TIMEOUT") == 0);
    idle(NOTICE_TICKS);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_COLLECT);
    CHECK_EQ_INT(cal.round, 0);
    CHECK_EQ_INT(cal.point, 0);
    CHECK_EQ_INT(saves, 0);
}

static void test_touch_down_at_target_is_ignored(void)
{
    setup_raw(true, false);
    /* a finger already down when the first target appears */
    for (int i = 0; i < 6; ++i) {
        tick(true, 1234, 1234);
    }
    tick(false, 0, 0);
    CHECK_EQ_INT(cal.point, 0);
    CHECK_EQ_INT(cal.round, 0);

    tap(P[0], P[1], 0);
    CHECK_EQ_INT(cal.point, 1);
    CHECK_EQ_INT(cal.sets[0][0], P[0]); /* not polluted by the first touch */
    CHECK_EQ_INT(cal.sets[0][1], P[1]);

    /* a touch too short to be a tap */
    tick(true, 900, 900);
    tick(true, 900, 900);
    tick(false, 0, 0);
    CHECK_EQ_INT(cal.point, 1);
    tap_corner(P, 1);
    CHECK_EQ_INT(cal.point, 2);
    CHECK_EQ_INT(cal.sets[0][2], P[2]);
    CHECK_EQ_INT(cal.sets[0][3], P[3]);

    /* the finger still down when the notice ends is skipped as well */
    setup(true);
    tap_round(P);
    uint16_t far[TOUCH_CAL_PARAM_COUNT];
    memcpy(far, P, sizeof(far));
    far[4] -= 400;
    tap_round(far);
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_NOTICE);
    for (int i = 0; i < NOTICE_TICKS + 3; ++i) {
        tick(true, 2000, 2000);
    }
    CHECK_EQ_INT(cal.state, GE_TOUCH_CAL_COLLECT);
    tick(false, 0, 0);
    CHECK_EQ_INT(cal.point, 0);
}

static void tick_held(uint32_t held)
{
    ge_raw_input_t raw = { .held = held };
    ge_engine_tick(&engine, &raw);
}

static void test_start_skips_without_saving(void)
{
    setup(true);
    tap_corner(P, 0);                         /* some progress */
    tick_held(GE_BTN_START);
    CHECK(saves == 0);
    CHECK(ge_engine_top(&engine) == &next_scene);

    /* also from the confirm screen */
    setup(true);
    reach_confirm();
    tick_held(0);
    tick_held(GE_BTN_START);
    CHECK(saves == 0);
    CHECK(ge_engine_top(&engine) == &next_scene);
}

static void test_start_held_at_scene_start_is_ignored(void)
{
    setup_raw(true, false);
    tick_held(GE_BTN_START);                  /* first tick: ignored */
    tick_held(GE_BTN_START);                  /* still held: no new edge */
    tick_held(GE_BTN_START);
    CHECK(ge_engine_top(&engine) == &cal.scene);
    tick_held(0);
    tick_held(GE_BTN_START);                  /* released and pressed again */
    CHECK(ge_engine_top(&engine) == &next_scene);
    CHECK(saves == 0);
}

int main(void)
{
    RUN(test_start_skips_without_saving);
    RUN(test_start_held_at_scene_start_is_ignored);
    RUN(test_flow_save);
    RUN(test_mismatch_restarts);
    RUN(test_orientation_and_invalid);
    RUN(test_retry);
    RUN(test_confirm_ignores_misses_and_times_out);
    RUN(test_touch_down_at_target_is_ignored);
    return g_failures == 0 ? 0 : 1;
}
