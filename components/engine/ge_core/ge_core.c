#include "ge_core.h"

#include <string.h>

void ge_engine_init(ge_engine_t *engine, const ge_platform_t *platform, ge_pixel_t *strip_a,
                    ge_pixel_t *strip_b, uint32_t tick_hz)
{
    memset(engine, 0, sizeof(*engine));
    ge_gfx_init(&engine->gfx);
    engine->platform_ = platform;
    engine->strip_[0] = strip_a;
    engine->strip_[1] = strip_b;
    engine->tick_hz_ = tick_hz > 0 ? tick_hz : 30;
    engine->tick_us_ = 1000000 / (int64_t)engine->tick_hz_;
}

uint32_t ge_engine_tick_hz(const ge_engine_t *engine)
{
    return engine->tick_hz_;
}

void ge_engine_set_touchpad(ge_engine_t *engine, const ge_touchpad_t *pad)
{
    engine->touchpad_ = pad;
}

uint32_t ge_touchpad_buttons(const ge_touchpad_t *pad, bool touching, int16_t x, int16_t y)
{
    uint32_t buttons = 0;
    if (pad == NULL || !touching) {
        return 0;
    }
    for (int i = 0; i < pad->count; ++i) {
        const ge_touchpad_zone_t *z = &pad->zones[i];
        if (x >= z->x && y >= z->y && (int)x < (int)z->x + z->w && (int)y < (int)z->y + z->h) {
            buttons |= z->buttons;
        }
    }
    return buttons;
}

void ge_engine_start(ge_engine_t *engine, const ge_scene_t *scene)
{
    engine->stack_[0] = scene;
    engine->depth_ = 1;
    if (scene->enter != NULL) {
        scene->enter(scene->ctx, engine);
    }
}

const ge_scene_t *ge_engine_top(const ge_engine_t *engine)
{
    return engine->depth_ > 0 ? engine->stack_[engine->depth_ - 1] : NULL;
}

static bool request(ge_engine_t *engine, ge_scene_op_t op, const ge_scene_t *scene)
{
    if (engine->pending_op_ != GE_SCENE_OP_NONE) {
        return false;
    }
    if (op == GE_SCENE_OP_PUSH && engine->depth_ >= GE_SCENE_STACK_MAX) {
        return false;
    }
    if (op == GE_SCENE_OP_POP && engine->depth_ <= 1) {
        return false;
    }
    if (op != GE_SCENE_OP_POP && scene == NULL) {
        return false;
    }
    engine->pending_op_ = op;
    engine->pending_scene_ = scene;
    return true;
}

bool ge_engine_push(ge_engine_t *engine, const ge_scene_t *scene)
{
    return request(engine, GE_SCENE_OP_PUSH, scene);
}

bool ge_engine_pop(ge_engine_t *engine)
{
    return request(engine, GE_SCENE_OP_POP, NULL);
}

bool ge_engine_replace(ge_engine_t *engine, const ge_scene_t *scene)
{
    return request(engine, GE_SCENE_OP_REPLACE, scene);
}

static void leave_top(ge_engine_t *engine)
{
    const ge_scene_t *top = ge_engine_top(engine);
    if (top != NULL && top->leave != NULL) {
        top->leave(top->ctx, engine);
    }
}

static void enter_top(ge_engine_t *engine)
{
    const ge_scene_t *top = ge_engine_top(engine);
    if (top != NULL && top->enter != NULL) {
        top->enter(top->ctx, engine);
    }
}

/*
 * A pushed scene's leave() runs when it is popped, and the scene under it
 * gets enter() again, so every scene can (re)build its picture in enter().
 */
static void apply_pending(ge_engine_t *engine)
{
    ge_scene_op_t op = engine->pending_op_;
    const ge_scene_t *scene = engine->pending_scene_;
    engine->pending_op_ = GE_SCENE_OP_NONE;
    engine->pending_scene_ = NULL;

    switch (op) {
    case GE_SCENE_OP_PUSH:
        leave_top(engine);
        engine->stack_[engine->depth_++] = scene;
        enter_top(engine);
        break;
    case GE_SCENE_OP_POP:
        leave_top(engine);
        --engine->depth_;
        enter_top(engine);
        break;
    case GE_SCENE_OP_REPLACE:
        leave_top(engine);
        engine->stack_[engine->depth_ - 1] = scene;
        enter_top(engine);
        break;
    case GE_SCENE_OP_NONE:
    default:
        break;
    }
}

void ge_engine_tick(ge_engine_t *engine, const ge_raw_input_t *raw)
{
    uint32_t held = raw->held | ge_touchpad_buttons(engine->touchpad_, raw->touching, raw->touch_x, raw->touch_y);
    ge_input_t in = {
        .held = held,
        .pressed = held & ~engine->prev_held_,
        .released = ~held & engine->prev_held_,
        .touching = raw->touching,
        .touch_began = raw->touching && !engine->prev_touching_,
        .touch_ended = !raw->touching && engine->prev_touching_,
        .touch_x = raw->touch_x,
        .touch_y = raw->touch_y,
        .touch_raw_x = raw->touch_raw_x,
        .touch_raw_y = raw->touch_raw_y,
    };
    engine->prev_held_ = held;
    engine->prev_touching_ = raw->touching;

    const ge_scene_t *top = ge_engine_top(engine);
    if (top != NULL && top->update != NULL) {
        top->update(top->ctx, engine, &in);
    }
    apply_pending(engine);
    ++engine->stats.ticks;
}

static int64_t now_us(const ge_engine_t *engine)
{
    const ge_platform_t *p = engine->platform_;
    return (p != NULL && p->now_us != NULL) ? p->now_us(p->ctx) : 0;
}

void ge_engine_render(ge_engine_t *engine)
{
    const ge_platform_t *p = engine->platform_;
    uint32_t mask = ge_gfx_begin_frame(&engine->gfx);
    if (mask == 0) {
        return;
    }
    int64_t start = now_us(engine);
    p->frame_begin(p->ctx);
    uint32_t sent = 0;
    uint32_t compose_sum = 0;
    uint32_t compose_max = 0;
    for (int s = 0; s < GE_STRIP_COUNT; ++s) {
        if (!(mask & (1u << s))) {
            continue;
        }
        /* The buffer used two pushes ago is free: the push in between
           waited for it. */
        ge_pixel_t *buf = engine->strip_[sent & 1u];
        int64_t compose_start = now_us(engine);
        ge_gfx_render_strip(&engine->gfx, s, buf);
        uint32_t compose = (uint32_t)(now_us(engine) - compose_start);
        compose_sum += compose;
        if (compose > compose_max) {
            compose_max = compose;
        }
        p->push_strip(p->ctx, s * GE_STRIP_H, buf);
        ++sent;
    }
    p->frame_end(p->ctx);
    engine->stats.frames++;
    engine->stats.strips_sent += sent;
    engine->stats.last_render_us = (uint32_t)(now_us(engine) - start);
    engine->stats.last_strips = (uint16_t)sent;
    engine->stats.last_compose_us = compose_sum;
    engine->stats.last_compose_strip_max_us = compose_max;
    if (compose_max > engine->stats.compose_strip_peak_us) {
        engine->stats.compose_strip_peak_us = compose_max;
    }
}

static void update_fps(ge_engine_t *engine, int64_t now)
{
    ++engine->fps_window_frames_;
    int64_t elapsed = now - engine->fps_window_start_us_;
    if (elapsed >= 1000000) {
        engine->stats.fps_x10 = (uint16_t)((int64_t)engine->fps_window_frames_ * 10000000 / elapsed);
        engine->fps_window_frames_ = 0;
        engine->fps_window_start_us_ = now;
    }
}

void ge_engine_step(ge_engine_t *engine)
{
    const ge_platform_t *p = engine->platform_;
    int64_t now = p->now_us(p->ctx);
    if (!engine->clock_started_) {
        engine->clock_started_ = true;
        engine->last_time_us_ = now;
        engine->fps_window_start_us_ = now;
        engine->backlog_us_ = engine->tick_us_; /* run the first tick at once */
    }
    engine->backlog_us_ += now - engine->last_time_us_;
    engine->last_time_us_ = now;

    if (engine->backlog_us_ < engine->tick_us_) {
        p->idle_us(p->ctx, engine->tick_us_ - engine->backlog_us_);
        return;
    }

    int ticks = 0;
    while (engine->backlog_us_ >= engine->tick_us_ && ticks < GE_MAX_TICKS_PER_FRAME) {
        ge_raw_input_t raw = { 0 };
        p->read_input(p->ctx, &raw);
        ge_engine_tick(engine, &raw);
        engine->backlog_us_ -= engine->tick_us_;
        ++ticks;
    }
    if (engine->backlog_us_ >= engine->tick_us_) {
        engine->stats.dropped_ticks += (uint32_t)(engine->backlog_us_ / engine->tick_us_);
        engine->backlog_us_ %= engine->tick_us_;
    }

    ge_engine_render(engine);
    update_fps(engine, p->now_us(p->ctx));
}
