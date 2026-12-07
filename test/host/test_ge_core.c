/* ge_core: tick timing, input edges, scene stack order, strip pushes. */

#include <string.h>
#include "ge_core.h"
#include "test_support.h"

typedef struct {
    int64_t now;
    int64_t read_step; /* added to now after each read, to give work a duration */
    int64_t idled;
    uint32_t held;
    int pushes;
    int push_y[GE_STRIP_COUNT * 4];
    const ge_pixel_t *push_buf[GE_STRIP_COUNT * 4];
    int frames;
} fake_t;

static fake_t fake;

static int64_t fake_now(void *ctx)
{
    fake_t *f = ctx;
    int64_t t = f->now;
    f->now += f->read_step;
    return t;
}
static void fake_idle(void *ctx, int64_t us) { ((fake_t *)ctx)->idled += us; ((fake_t *)ctx)->now += us; }
static void fake_input(void *ctx, ge_raw_input_t *out) { out->held = ((fake_t *)ctx)->held; }
static void fake_begin(void *ctx) { ((fake_t *)ctx)->frames++; }
static void fake_push(void *ctx, int y, const ge_pixel_t *px)
{
    fake_t *f = ctx;
    f->push_y[f->pushes] = y;
    f->push_buf[f->pushes] = px;
    f->pushes++;
}
static void fake_end(void *ctx) { (void)ctx; }

static const ge_platform_t platform = {
    .ctx = &fake,
    .now_us = fake_now,
    .idle_us = fake_idle,
    .read_input = fake_input,
    .frame_begin = fake_begin,
    .push_strip = fake_push,
    .frame_end = fake_end,
};

static ge_engine_t engine;
static ge_pixel_t strip_a[GE_STRIP_PIXELS];
static ge_pixel_t strip_b[GE_STRIP_PIXELS];

/* A scene that logs calls into a string, and does what it is told on its next update. */
static char log_buf[256];
static void log_add(const char *s) { strncat(log_buf, s, sizeof(log_buf) - strlen(log_buf) - 1); }

typedef struct {
    const char *name;
    int updates;
    ge_input_t last;
    const ge_scene_t *push_next;
    bool pop_next;
} scene_ctx_t;

static void s_enter(void *ctx, ge_engine_t *e) { (void)e; log_add("+"); log_add(((scene_ctx_t *)ctx)->name); }
static void s_leave(void *ctx, ge_engine_t *e) { (void)e; log_add("-"); log_add(((scene_ctx_t *)ctx)->name); }
static void s_update(void *ctx, ge_engine_t *e, const ge_input_t *in)
{
    scene_ctx_t *c = ctx;
    c->updates++;
    c->last = *in;
    if (c->push_next != NULL) {
        CHECK(ge_engine_push(e, c->push_next));
        CHECK(!ge_engine_pop(e)); /* one request per tick */
        c->push_next = NULL;
    }
    if (c->pop_next) {
        CHECK(ge_engine_pop(e));
        c->pop_next = false;
    }
}

static scene_ctx_t ctx_a, ctx_b;
static const ge_scene_t scene_a = { "a", &ctx_a, s_enter, s_update, s_leave };
static const ge_scene_t scene_b = { "b", &ctx_b, s_enter, s_update, s_leave };

static void setup(void)
{
    memset(&fake, 0, sizeof(fake));
    memset(&ctx_a, 0, sizeof(ctx_a));
    memset(&ctx_b, 0, sizeof(ctx_b));
    ctx_a.name = "a";
    ctx_b.name = "b";
    log_buf[0] = '\0';
    fake.now = 1000000;
    ge_engine_init(&engine, &platform, strip_a, strip_b, 50); /* 20 ms ticks */
    ge_engine_start(&engine, &scene_a);
}

static void test_first_step_ticks_and_draws_everything(void)
{
    setup();
    ge_engine_step(&engine);
    CHECK_EQ_INT(ctx_a.updates, 1);
    CHECK_EQ_INT(fake.frames, 1);
    CHECK_EQ_INT(fake.pushes, GE_STRIP_COUNT);
    for (int i = 0; i < GE_STRIP_COUNT; ++i) {
        CHECK_EQ_INT(fake.push_y[i], i * GE_STRIP_H);
        CHECK(fake.push_buf[i] == ((i & 1) ? strip_b : strip_a));
    }
}

static void test_idles_until_next_tick(void)
{
    setup();
    ge_engine_step(&engine);
    fake.now += 5000;
    ge_engine_step(&engine);
    CHECK_EQ_INT(ctx_a.updates, 1);
    CHECK_EQ_INT(fake.idled, 15000);
    ge_engine_step(&engine); /* idle moved the clock to the tick */
    CHECK_EQ_INT(ctx_a.updates, 2);
    CHECK_EQ_INT(fake.frames, 1); /* nothing changed: no strips, no frame */
}

static void test_late_frame_catches_up_two_ticks_then_drops(void)
{
    setup();
    ge_engine_step(&engine);
    fake.now += 20000 * 5 + 7000; /* five ticks late */
    ge_engine_step(&engine);
    CHECK_EQ_INT(ctx_a.updates, 1 + GE_MAX_TICKS_PER_FRAME);
    CHECK_EQ_INT(engine.stats.dropped_ticks, 3);
    fake.now += 13000; /* the 7 ms remainder was kept */
    ge_engine_step(&engine);
    CHECK_EQ_INT(ctx_a.updates, 2 + GE_MAX_TICKS_PER_FRAME);
}

static void test_compose_stats(void)
{
    setup();
    fake.read_step = 7; /* each compose spans one read: 7 us */
    ge_engine_render(&engine);
    CHECK_EQ_INT(engine.stats.last_strips, GE_STRIP_COUNT);
    CHECK_EQ_INT(engine.stats.last_compose_us, 7 * GE_STRIP_COUNT);
    CHECK_EQ_INT(engine.stats.last_compose_strip_max_us, 7);
    CHECK_EQ_INT(engine.stats.compose_strip_peak_us, 7);

    /* One strip, faster: last_* follow it, the peak stays until reset. */
    fake.read_step = 3;
    ge_gfx_invalidate_rect(&engine.gfx, 0, GE_STRIP_H, 1, 1);
    ge_engine_render(&engine);
    CHECK_EQ_INT(engine.stats.last_strips, 1);
    CHECK_EQ_INT(engine.stats.last_compose_us, 3);
    CHECK_EQ_INT(engine.stats.last_compose_strip_max_us, 3);
    CHECK_EQ_INT(engine.stats.compose_strip_peak_us, 7);
    engine.stats.compose_strip_peak_us = 0;
    ge_gfx_invalidate_rect(&engine.gfx, 0, GE_STRIP_H, 1, 1);
    ge_engine_render(&engine);
    CHECK_EQ_INT(engine.stats.compose_strip_peak_us, 3);
}

static void test_input_edges(void)
{
    setup();
    ge_raw_input_t raw = { .held = GE_BTN_A };
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.pressed, GE_BTN_A);
    raw.held = GE_BTN_A | GE_BTN_B;
    raw.touching = true;
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.pressed, GE_BTN_B);
    CHECK_EQ_INT(ctx_a.last.held, GE_BTN_A | GE_BTN_B);
    CHECK(ctx_a.last.touch_began);
    raw.held = GE_BTN_B;
    raw.touching = false;
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.released, GE_BTN_A);
    CHECK_EQ_INT(ctx_a.last.pressed, 0);
    CHECK(ctx_a.last.touch_ended);
}

static void test_scene_stack_order(void)
{
    setup();
    ge_raw_input_t raw = { 0 };
    ctx_a.push_next = &scene_b;
    ge_engine_tick(&engine, &raw);
    CHECK(ge_engine_top(&engine) == &scene_b);
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_b.updates, 1);
    CHECK_EQ_INT(ctx_a.updates, 1);
    ctx_b.pop_next = true;
    ge_engine_tick(&engine, &raw);
    CHECK(ge_engine_top(&engine) == &scene_a);
    CHECK(strcmp(log_buf, "+a-a+b-b+a") == 0);
    CHECK(!ge_engine_pop(&engine)); /* never pops the last scene */
}

static void test_raw_touch_passthrough_and_tick_hz(void)
{
    setup();
    CHECK_EQ_INT(ge_engine_tick_hz(&engine), 50);
    ge_raw_input_t raw = { .touching = true, .touch_x = 5, .touch_y = 6, .touch_raw_x = 1234, .touch_raw_y = 4000 };
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.touch_raw_x, 1234);
    CHECK_EQ_INT(ctx_a.last.touch_raw_y, 4000);
}

static void test_touchpad_buttons_pure(void)
{
    static const ge_touchpad_zone_t zones[] = {
        { 0, 100, 60, 60, GE_BTN_LEFT },
        { 0, 100, 60, 30, GE_BTN_UP },   /* overlaps LEFT's upper half: a diagonal */
        { 260, 100, 60, 60, GE_BTN_A },
    };
    const ge_touchpad_t pad = { zones, 3 };
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, true, 10, 150), GE_BTN_LEFT);
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, true, 10, 110), GE_BTN_LEFT | GE_BTN_UP);
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, true, 270, 100), GE_BTN_A);
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, true, 60, 150), 0);   /* x == x + w is outside */
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, true, 10, 160), 0);   /* y == y + h is outside */
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, true, -1, 120), 0);
    CHECK_EQ_INT(ge_touchpad_buttons(&pad, false, 10, 150), 0);  /* not touching */
    CHECK_EQ_INT(ge_touchpad_buttons(NULL, true, 10, 150), 0);
}

static void test_touchpad_edges(void)
{
    static const ge_touchpad_zone_t zones[] = { { 260, 100, 60, 60, GE_BTN_A } };
    const ge_touchpad_t pad = { zones, 1 };
    setup();
    ge_engine_set_touchpad(&engine, &pad);

    ge_raw_input_t raw = { .touching = true, .touch_x = 280, .touch_y = 120 };
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.held, GE_BTN_A);
    CHECK_EQ_INT(ctx_a.last.pressed, GE_BTN_A);
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.held, GE_BTN_A);
    CHECK_EQ_INT(ctx_a.last.pressed, 0);

    raw.held = GE_BTN_START; /* a real button is OR-ed with the pad */
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.held, GE_BTN_A | GE_BTN_START);
    CHECK_EQ_INT(ctx_a.last.pressed, GE_BTN_START);

    raw.held = 0;
    raw.touch_x = 100; /* slid off the zone */
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.held, 0);
    CHECK_EQ_INT(ctx_a.last.released, GE_BTN_A | GE_BTN_START);
    CHECK(ctx_a.last.touching);

    ge_engine_set_touchpad(&engine, NULL); /* no pad: raw state only */
    raw.touch_x = 280;
    ge_engine_tick(&engine, &raw);
    CHECK_EQ_INT(ctx_a.last.held, 0);
}

int main(void)
{
    RUN(test_raw_touch_passthrough_and_tick_hz);
    RUN(test_touchpad_buttons_pure);
    RUN(test_touchpad_edges);
    RUN(test_first_step_ticks_and_draws_everything);
    RUN(test_idles_until_next_tick);
    RUN(test_late_frame_catches_up_two_ticks_then_drops);
    RUN(test_compose_stats);
    RUN(test_input_edges);
    RUN(test_scene_stack_order);
    return g_failures == 0 ? 0 : 1;
}
