#pragma once

/*
 * ge_touch_cal_scene: touch calibration as a ge_core scene.
 *
 * Flow (modelled on esp32_project cyd_input.c): two rounds of 4 targets ->
 * touch_cal_check_pair() -> a confirm screen with SAVE and RETRY buttons,
 * hit-tested through the NEW candidate calibration (so a calibration that
 * cannot reach the buttons cannot be saved) -> save() and ge_engine_replace()
 * to `next`. Every failure (INVALID / ORIENTATION / MISMATCH, RETRY, a
 * 20 s timeout on the confirm screen) shows a short notice and starts again
 * from round 1; the scene only ends on SAVE, or on START (an escape hatch for a broken or
 * mis-oriented panel: goes to `next` without calling save()). START is
 * edge-only and ignored on the scene's first tick.
 *
 * The scene owns the whole picture: enter() clears gfx (all layers, sprites,
 * palette) and draws with ge_font on the TEXT layer, the buttons on BG0 and
 * the target marker as sprite 0. It reads ge_input_t.touch_raw_x/y, not the
 * mapped touch_x/y, and takes timeouts from ge_engine_tick_hz().
 *
 * Statics: the scene object (ge_touch_cal_scene_t, about 6 KB with the font
 * and maps) must stay alive and in place while the scene runs.
 *
 * Pure C; no ESP-IDF.
 */

#include <stdbool.h>
#include <stdint.h>
#include "ge_core.h"
#include "ge_font.h"
#include "ge_touch_map.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GE_TOUCH_CAL_ROUNDS 2
/* A touch shorter than this many ticks is not a tap. */
#define GE_TOUCH_CAL_MIN_SAMPLES 3
#define GE_TOUCH_CAL_CONFIRM_TIMEOUT_MS 20000
#define GE_TOUCH_CAL_NOTICE_MS 1500

#define GE_TOUCH_CAL_TEXT_W (GE_SCREEN_W / 8)
#define GE_TOUCH_CAL_TEXT_H (GE_SCREEN_H / 8)

typedef struct {
    ge_touch_geom_t geom;
    /* true: the default range's affine is the expected orientation (rejects
       mirrored / upside-down / wrong-order rounds); false: skip that check. */
    bool check_orientation;
    /* Called once with the averaged 8 raw values (NVS blob order) when SAVE is hit. */
    void (*save)(void *ctx, const uint16_t params[TOUCH_CAL_PARAM_COUNT]);
    void *save_ctx;
    /* ge_engine_replace()d to after save(). */
    const ge_scene_t *next;
} ge_touch_cal_config_t;

typedef enum {
    GE_TOUCH_CAL_COLLECT = 0,  /* waiting for taps on the targets */
    GE_TOUCH_CAL_CONFIRM,      /* SAVE / RETRY buttons */
    GE_TOUCH_CAL_NOTICE,       /* a message, then start over */
    GE_TOUCH_CAL_DONE,         /* saved; waiting for the engine to switch */
} ge_touch_cal_state_t;

typedef struct {
    ge_scene_t scene;          /* pass &s->scene to ge_engine_start()/replace() */
    ge_touch_cal_config_t config;

    /* State, public for tests and for reading progress; do not write. */
    ge_touch_cal_state_t state;
    int round;                 /* 0..GE_TOUCH_CAL_ROUNDS-1 */
    int point;                 /* 0..3 */
    touch_cal_check_t last_check;
    const char *notice;        /* message shown in NOTICE */

    uint16_t sets[GE_TOUCH_CAL_ROUNDS][TOUCH_CAL_PARAM_COUNT];
    uint16_t params[TOUCH_CAL_PARAM_COUNT];   /* the averaged, checked set */
    ge_touch_map_t candidate;
    touch_cal_affine_t reference;
    bool has_reference;
    touch_cal_rect_t save_rect;
    touch_cal_rect_t retry_rect;

    /* Private */
    int32_t sum_x_, sum_y_;
    int samples_;
    bool tracking_;
    bool fresh_;
    bool first_tick_;
    int ticks_left_;
    uint32_t tick_hz_;
    ge_font_t font_;
    uint16_t text_map_[GE_TOUCH_CAL_TEXT_W * GE_TOUCH_CAL_TEXT_H];
    uint16_t bg_map_[GE_TOUCH_CAL_TEXT_W * GE_TOUCH_CAL_TEXT_H];
    uint8_t bg_tile_[8 * 8 / 2];
    ge_tileset_t bg_tiles_;
    uint8_t marker_px_[16 * 16 / 2];
    ge_image_t marker_;
} ge_touch_cal_scene_t;

/* Fills s->scene (name "touch_cal") and stores the config. Call once; then start or replace to &s->scene. */
void ge_touch_cal_scene_init(ge_touch_cal_scene_t *s, const ge_touch_cal_config_t *config);

#ifdef __cplusplus
}
#endif
