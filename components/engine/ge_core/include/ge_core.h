#pragma once

/*
 * ge_core: fixed-step game loop and scene stack.
 *
 * Pure C. Everything the loop needs from the outside world (clock, input,
 * LCD) comes through ge_platform_t, so the same loop runs on the device, in
 * the simulator and in host tests.
 *
 * One tick: read input -> top scene's update() -> apply a pending scene
 * change. Scenes draw by changing engine->gfx; after the ticks the engine
 * sends the strips that changed.
 *
 * Concurrency: one task owns the engine. Nothing here is thread-safe.
 */

#include <stdbool.h>
#include <stdint.h>
#include "ge_gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Logical buttons. Input backends map their keys onto these. */
#define GE_BTN_UP (1u << 0)
#define GE_BTN_DOWN (1u << 1)
#define GE_BTN_LEFT (1u << 2)
#define GE_BTN_RIGHT (1u << 3)
#define GE_BTN_A (1u << 4)
#define GE_BTN_B (1u << 5)
#define GE_BTN_C (1u << 6)
#define GE_BTN_D (1u << 7)
#define GE_BTN_E (1u << 8)
#define GE_BTN_F (1u << 9)
#define GE_BTN_START (1u << 10)
#define GE_BTN_SELECT (1u << 11)

/* What the platform reports for one tick. */
typedef struct {
    uint32_t held;
    bool touching;
    int16_t touch_x;
    int16_t touch_y;
    /* Raw XPT2046 values 0..4095 behind touch_x/touch_y, passed through
       unchanged (the calibration scene needs them). */
    int16_t touch_raw_x;
    int16_t touch_raw_y;
} ge_raw_input_t;

/* What a scene sees: the raw state plus edges against the previous tick. */
typedef struct {
    uint32_t held;
    uint32_t pressed;   /* down this tick, up the previous one */
    uint32_t released;  /* up this tick, down the previous one */
    bool touching;
    bool touch_began;
    bool touch_ended;
    int16_t touch_x;
    int16_t touch_y;
    int16_t touch_raw_x;
    int16_t touch_raw_y;
} ge_input_t;

/*
 * Virtual touch pad: rectangles on the screen that act as buttons. While the
 * touch point is inside a zone, that zone's `buttons` count as held (OR-ed
 * into the platform's held mask before the edges are computed, so pad
 * buttons get pressed/released like real ones). Zones may overlap; every
 * zone containing the point counts, so a corner shared by two zones is a
 * diagonal. The XPT2046 is single touch: two fingers report one point in
 * between, so a pad cannot do two simultaneous buttons that are far apart.
 */
typedef struct {
    int16_t x, y, w, h;   /* screen pixels; contains x <= px < x + w */
    uint32_t buttons;     /* GE_BTN_* mask */
} ge_touchpad_zone_t;

typedef struct {
    const ge_touchpad_zone_t *zones;
    int count;
} ge_touchpad_t;

/* OR of the buttons of every zone containing (x, y); 0 when not touching or pad is NULL. */
uint32_t ge_touchpad_buttons(const ge_touchpad_t *pad, bool touching, int16_t x, int16_t y);

typedef struct {
    void *ctx;
    int64_t (*now_us)(void *ctx);
    /* Called when there is nothing to do for `us` microseconds. */
    void (*idle_us)(void *ctx, int64_t us);
    void (*read_input)(void *ctx, ge_raw_input_t *out);
    /* One frame is frame_begin, push_strip for each changed strip, frame_end.
       push_strip follows the cyd_lcd_push() buffer rule: the buffer is the
       platform's until the next push_strip or frame_end returns. */
    void (*frame_begin)(void *ctx);
    void (*push_strip)(void *ctx, int y, const ge_pixel_t *pixels);
    void (*frame_end)(void *ctx);
} ge_platform_t;

typedef struct ge_engine ge_engine_t;

typedef struct {
    const char *name;
    void *ctx;
    void (*enter)(void *ctx, ge_engine_t *engine);           /* optional */
    void (*update)(void *ctx, ge_engine_t *engine, const ge_input_t *input);
    void (*leave)(void *ctx, ge_engine_t *engine);           /* optional */
} ge_scene_t;

#define GE_SCENE_STACK_MAX 4
/* A late frame runs at most this many ticks before drawing, then drops the
   rest of the backlog, so slowdowns do not snowball. */
#define GE_MAX_TICKS_PER_FRAME 2

typedef struct {
    uint32_t ticks;            /* updates run */
    uint32_t frames;           /* frames rendered (at least one strip sent) */
    uint32_t strips_sent;
    uint32_t dropped_ticks;    /* ticks skipped to catch up */
    uint32_t last_render_us;   /* time of the last render, 0 without a clock */
    /* Compose = ge_gfx_render_strip only, without waiting for or sending
       pixels. With DMA, a strip whose compose is longer than its transfer
       makes the frame slower than the bus alone. All 0 without a clock. */
    uint16_t last_strips;               /* strips sent by the last render */
    uint32_t last_compose_us;           /* sum over the strips of the last render */
    uint32_t last_compose_strip_max_us; /* slowest strip of the last render */
    uint32_t compose_strip_peak_us;     /* slowest strip so far; the caller may reset it to 0 */
    uint16_t fps_x10;          /* loop passes that ran ticks, per second x10
                                  (ge_engine_step only; a pass may send 0 strips) */
} ge_stats_t;

typedef enum {
    GE_SCENE_OP_NONE = 0,
    GE_SCENE_OP_PUSH,
    GE_SCENE_OP_POP,
    GE_SCENE_OP_REPLACE,
} ge_scene_op_t;

struct ge_engine {
    ge_gfx_t gfx;
    ge_stats_t stats;

    /* Private */
    const ge_platform_t *platform_;
    ge_pixel_t *strip_[2];
    const ge_scene_t *stack_[GE_SCENE_STACK_MAX];
    int depth_;
    ge_scene_op_t pending_op_;
    const ge_scene_t *pending_scene_;
    const ge_touchpad_t *touchpad_;
    uint32_t tick_hz_;
    uint32_t prev_held_;
    bool prev_touching_;
    int64_t tick_us_;
    int64_t last_time_us_;
    int64_t backlog_us_;
    bool clock_started_;
    int64_t fps_window_start_us_;
    uint32_t fps_window_frames_;
};

/*
 * strip_a / strip_b: two buffers of GE_STRIP_PIXELS each, readable by the
 * platform's push_strip (DMA-capable on the device). tick_hz: updates per
 * second, e.g. 30 or 60.
 */
void ge_engine_init(ge_engine_t *engine, const ge_platform_t *platform, ge_pixel_t *strip_a,
                    ge_pixel_t *strip_b, uint32_t tick_hz);

/* Enters the first scene right away. */
void ge_engine_start(ge_engine_t *engine, const ge_scene_t *scene);

/*
 * Scene changes requested from update() take effect after it returns:
 * leave() of the old scene, then enter() of the new one. One request per
 * tick; a second one returns false and is ignored. Popping the last scene
 * is refused.
 */
bool ge_engine_push(ge_engine_t *engine, const ge_scene_t *scene);
bool ge_engine_pop(ge_engine_t *engine);
bool ge_engine_replace(ge_engine_t *engine, const ge_scene_t *scene);

const ge_scene_t *ge_engine_top(const ge_engine_t *engine);

/* Updates per second given to ge_engine_init() (30 when it was 0). For timeouts counted in ticks. */
uint32_t ge_engine_tick_hz(const ge_engine_t *engine);

/*
 * Sets the virtual touch pad (NULL = none). The table must outlive its use;
 * it is not copied. Takes effect from the next tick.
 */
void ge_engine_set_touchpad(ge_engine_t *engine, const ge_touchpad_t *pad);

/*
 * Real-time loop body: runs the ticks that are due (at most
 * GE_MAX_TICKS_PER_FRAME), renders if any ran, otherwise idles until the
 * next tick. Call it forever from the game task.
 */
void ge_engine_step(ge_engine_t *engine);

/* Clock-free pieces, for the simulator's export mode and tests. */
void ge_engine_tick(ge_engine_t *engine, const ge_raw_input_t *raw);
void ge_engine_render(ge_engine_t *engine);

#ifdef __cplusplus
}
#endif
