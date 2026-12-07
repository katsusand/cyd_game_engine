#include "ge_touch_cal_scene.h"

#include <stdio.h>
#include <string.h>

enum {
    BANK_BG = 0,
    BANK_SAVE = 1,
    BANK_RETRY = 2,
    BANK_TEXT = 3,
    BANK_WARN = 4,
    BANK_MARKER = 5,
};

#define MARKER_SLOT 0
#define EMPTY_CELL GE_TILE_INDEX_MASK /* past the tileset: transparent */
#define BUTTON_COL_SAVE 4
#define BUTTON_COL_RETRY 22
#define BUTTON_COLS 14
#define BUTTON_ROW 14
#define BUTTON_ROWS 6

static int ms_to_ticks(const ge_touch_cal_scene_t *s, int ms)
{
    int ticks = (int)((int64_t)ms * (int64_t)s->tick_hz_ / 1000);
    return ticks > 0 ? ticks : 1;
}

static void put4(uint8_t *px, int stride_px, int x, int y, uint8_t v)
{
    uint8_t *b = &px[y * (stride_px / 2) + x / 2];
    if (x & 1) {
        *b = (uint8_t)((*b & 0xF0u) | v);
    } else {
        *b = (uint8_t)((*b & 0x0Fu) | (v << 4));
    }
}

static void build_art(ge_touch_cal_scene_t *s)
{
    memset(s->bg_tile_, 0x11, sizeof(s->bg_tile_)); /* solid colour 1 */
    s->bg_tiles_ = (ge_tileset_t){ .bpp = 4, .tile_size = 8, .count = 1, .data = s->bg_tile_ };

    /* 16x16 marker: a ring and a cross through the middle, colour 1; the
       sprite is placed so that pixel (8, 8) lies on the target. */
    memset(s->marker_px_, 0, sizeof(s->marker_px_));
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            int dx = x - 8;
            int dy = y - 8;
            int d2 = dx * dx + dy * dy;
            bool ring = d2 >= 30 && d2 <= 49;
            bool cross = (dx == 0 || dy == 0) && d2 <= 49 && d2 >= 4;
            if (ring || cross) {
                put4(s->marker_px_, 16, x, y, 1);
            }
        }
    }
    s->marker_ = (ge_image_t){ .w = 16, .h = 16, .bpp = 4, .data = s->marker_px_ };
}

static void print_center(ge_touch_cal_scene_t *s, ge_engine_t *e, int row, const char *text, uint8_t bank)
{
    int col = (GE_TOUCH_CAL_TEXT_W - (int)strlen(text)) / 2;
    ge_font_print(&e->gfx, s->text_map_, col, row, text, bank);
}

static void fill_button(ge_touch_cal_scene_t *s, int col, uint8_t bank)
{
    for (int r = BUTTON_ROW; r < BUTTON_ROW + BUTTON_ROWS; ++r) {
        for (int c = col; c < col + BUTTON_COLS; ++c) {
            s->bg_map_[r * GE_TOUCH_CAL_TEXT_W + c] = GE_TILE(0, bank, 0);
        }
    }
}

/* Rebuilds the picture for the current state. */
static void draw(ge_touch_cal_scene_t *s, ge_engine_t *e)
{
    ge_gfx_t *gfx = &e->gfx;
    ge_font_clear(gfx, s->text_map_);
    for (int i = 0; i < GE_TOUCH_CAL_TEXT_W * GE_TOUCH_CAL_TEXT_H; ++i) {
        s->bg_map_[i] = EMPTY_CELL;
    }
    gfx->sprites[MARKER_SLOT].flags = 0;

    switch (s->state) {
    case GE_TOUCH_CAL_COLLECT: {
        char progress[48];
        int32_t tx, ty;
        ge_touch_cal_target(&s->config.geom, s->point, &tx, &ty);
        gfx->sprites[MARKER_SLOT] = (ge_sprite_t){
            .x = (int16_t)(tx - 8), .y = (int16_t)(ty - 8), .image = &s->marker_,
            .bank = BANK_MARKER, .flags = GE_SPRITE_VISIBLE,
        };
        print_center(s, e, 8, "TOUCH CALIBRATION", BANK_TEXT);
        print_center(s, e, 10, "TAP THE TARGET", BANK_TEXT);
        snprintf(progress, sizeof(progress), "ROUND %d/%d  POINT %d/%d", s->round + 1,
                 GE_TOUCH_CAL_ROUNDS, s->point + 1, TOUCH_CAL_POINT_COUNT);
        print_center(s, e, 12, progress, BANK_TEXT);
        print_center(s, e, GE_TOUCH_CAL_TEXT_H - 3, "START: SKIP", BANK_TEXT);
        break;
    }
    case GE_TOUCH_CAL_CONFIRM:
        print_center(s, e, 8, "TOUCH CALIBRATION", BANK_TEXT);
        print_center(s, e, 10, "SAVE THIS CALIBRATION?", BANK_TEXT);
        fill_button(s, BUTTON_COL_SAVE, BANK_SAVE);
        fill_button(s, BUTTON_COL_RETRY, BANK_RETRY);
        ge_font_print(gfx, s->text_map_, BUTTON_COL_SAVE + (BUTTON_COLS - 4) / 2, BUTTON_ROW + BUTTON_ROWS / 2,
                      "SAVE", BANK_TEXT);
        ge_font_print(gfx, s->text_map_, BUTTON_COL_RETRY + (BUTTON_COLS - 5) / 2, BUTTON_ROW + BUTTON_ROWS / 2,
                      "RETRY", BANK_TEXT);
        break;
    case GE_TOUCH_CAL_NOTICE:
        print_center(s, e, 10, s->notice != NULL ? s->notice : "", BANK_WARN);
        print_center(s, e, 12, "STARTING OVER", BANK_TEXT);
        break;
    case GE_TOUCH_CAL_DONE:
    default:
        break;
    }
    ge_gfx_invalidate_all(gfx); /* BG0 cells changed */
}

static void restart(ge_touch_cal_scene_t *s, ge_engine_t *e)
{
    s->state = GE_TOUCH_CAL_COLLECT;
    s->round = 0;
    s->point = 0;
    s->samples_ = 0;
    s->sum_x_ = s->sum_y_ = 0;
    s->tracking_ = false; /* a finger already down is not a tap */
    draw(s, e);
}

static void show_notice(ge_touch_cal_scene_t *s, ge_engine_t *e, const char *text)
{
    s->state = GE_TOUCH_CAL_NOTICE;
    s->notice = text;
    s->ticks_left_ = ms_to_ticks(s, GE_TOUCH_CAL_NOTICE_MS);
    draw(s, e);
}

/*
 * Follows one touch until the finger leaves and averages its raw samples.
 * Returns true once, on the release tick, when the touch lasted at least
 * GE_TOUCH_CAL_MIN_SAMPLES ticks. Only a touch that began after the current
 * target/dialog appeared counts (tracking_ starts at touch_began), so a
 * finger already down is skipped until it lifts.
 */
static bool read_tap(ge_touch_cal_scene_t *s, const ge_input_t *in, int32_t *raw_x, int32_t *raw_y)
{
    if (s->fresh_) {
        /* First tick of the scene: with no earlier tick to compare with (cold
           boot) a held finger looks like a new touch, so skip it. */
        s->fresh_ = false;
        if (in->touching) {
            return false;
        }
    }
    if (in->touching) {
        if (in->touch_began) {
            s->tracking_ = true;
            s->samples_ = 0;
            s->sum_x_ = s->sum_y_ = 0;
        }
        if (s->tracking_) {
            s->sum_x_ += in->touch_raw_x;
            s->sum_y_ += in->touch_raw_y;
            ++s->samples_;
        }
        return false;
    }
    bool tapped = s->tracking_ && s->samples_ >= GE_TOUCH_CAL_MIN_SAMPLES;
    if (tapped) {
        *raw_x = s->sum_x_ / s->samples_;
        *raw_y = s->sum_y_ / s->samples_;
    }
    s->tracking_ = false;
    return tapped;
}

static uint16_t clamp_raw(int32_t v)
{
    return (uint16_t)(v < 0 ? 0 : (v > 4095 ? 4095 : v));
}

static const char *check_text(touch_cal_check_t check)
{
    switch (check) {
    case TOUCH_CAL_CHECK_INVALID:
        return "INVALID";
    case TOUCH_CAL_CHECK_ORIENTATION:
        return "ORIENTATION";
    case TOUCH_CAL_CHECK_MISMATCH:
        return "MISMATCH";
    case TOUCH_CAL_CHECK_OK:
    default:
        return "";
    }
}

static void finish_rounds(ge_touch_cal_scene_t *s, ge_engine_t *e)
{
    touch_cal_affine_t affine;
    const ge_touch_geom_t *g = &s->config.geom;
    s->last_check = touch_cal_check_pair(s->sets[0], s->sets[1], s->has_reference ? &s->reference : NULL,
                                         ge_touch_cal_width(g), ge_touch_cal_height(g), s->params, &affine);
    if (s->last_check != TOUCH_CAL_CHECK_OK || !ge_touch_map_init(&s->candidate, g, s->params)) {
        show_notice(s, e, check_text(s->last_check == TOUCH_CAL_CHECK_OK ? TOUCH_CAL_CHECK_INVALID : s->last_check));
        return;
    }
    s->state = GE_TOUCH_CAL_CONFIRM;
    s->ticks_left_ = ms_to_ticks(s, GE_TOUCH_CAL_CONFIRM_TIMEOUT_MS);
    s->tracking_ = false;
    draw(s, e);
}

static void update_collect(ge_touch_cal_scene_t *s, ge_engine_t *e, const ge_input_t *in)
{
    int32_t rx, ry;
    if (!read_tap(s, in, &rx, &ry)) {
        return;
    }
    s->sets[s->round][s->point * 2] = clamp_raw(rx);
    s->sets[s->round][s->point * 2 + 1] = clamp_raw(ry);
    if (++s->point < TOUCH_CAL_POINT_COUNT) {
        draw(s, e);
        return;
    }
    s->point = 0;
    if (++s->round < GE_TOUCH_CAL_ROUNDS) {
        draw(s, e);
        return;
    }
    s->round = GE_TOUCH_CAL_ROUNDS - 1; /* keep progress in range */
    finish_rounds(s, e);
}

static void update_confirm(ge_touch_cal_scene_t *s, ge_engine_t *e, const ge_input_t *in)
{
    /* The timeout counts from the dialog, not from the last tap, so a
       mapping that misses everything still ends. */
    if (--s->ticks_left_ <= 0) {
        show_notice(s, e, "TIMEOUT");
        return;
    }
    int32_t rx, ry;
    if (!read_tap(s, in, &rx, &ry)) {
        return;
    }
    int32_t x, y;
    ge_touch_map_raw(&s->candidate, rx, ry, &x, &y);
    if (touch_cal_rect_contains(&s->save_rect, x, y)) {
        if (s->config.save != NULL) {
            s->config.save(s->config.save_ctx, s->params);
        }
        s->state = GE_TOUCH_CAL_DONE;
        ge_engine_replace(e, s->config.next);
    } else if (touch_cal_rect_contains(&s->retry_rect, x, y)) {
        restart(s, e);
    }
    /* A tap outside both buttons is ignored. */
}

static void scene_enter(void *ctx, ge_engine_t *e)
{
    ge_touch_cal_scene_t *s = ctx;
    ge_gfx_t *gfx = &e->gfx;

    s->tick_hz_ = ge_engine_tick_hz(e);
    s->fresh_ = true;
    s->first_tick_ = true;
    s->has_reference = s->config.check_orientation && ge_touch_reference_affine(&s->config.geom, &s->reference);
    s->last_check = TOUCH_CAL_CHECK_OK;
    s->notice = NULL;
    build_art(s);
    ge_font_init(&s->font_);

    ge_gfx_init(gfx);
    gfx->palette[0] = ge_rgb(16, 20, 40);
    gfx->palette[BANK_SAVE * 16 + 1] = ge_rgb(30, 140, 60);
    gfx->palette[BANK_RETRY * 16 + 1] = ge_rgb(170, 50, 50);
    gfx->palette[BANK_TEXT * 16 + 1] = ge_rgb(255, 255, 255);
    gfx->palette[BANK_WARN * 16 + 1] = ge_rgb(255, 220, 60);
    gfx->palette[BANK_MARKER * 16 + 1] = ge_rgb(255, 90, 90);
    gfx->layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .tiles = &s->bg_tiles_, .map = s->bg_map_,
        .map_w = GE_TOUCH_CAL_TEXT_W, .map_h = GE_TOUCH_CAL_TEXT_H,
    };
    ge_font_setup_layer(gfx, &s->font_, s->text_map_, GE_TOUCH_CAL_TEXT_W, GE_TOUCH_CAL_TEXT_H);
    restart(s, e);
}

static void scene_update(void *ctx, ge_engine_t *e, const ge_input_t *in)
{
    ge_touch_cal_scene_t *s = ctx;
    /* Escape hatch (broken or mis-oriented panel): START skips to next without saving.
       Edge only, and not on the first tick (a button held since before the scene). */
    bool first = s->first_tick_;
    s->first_tick_ = false;
    if (!first && s->state != GE_TOUCH_CAL_DONE && (in->pressed & GE_BTN_START)) {
        s->state = GE_TOUCH_CAL_DONE;
        ge_engine_replace(e, s->config.next);
        return;
    }
    switch (s->state) {
    case GE_TOUCH_CAL_COLLECT:
        update_collect(s, e, in);
        break;
    case GE_TOUCH_CAL_CONFIRM:
        update_confirm(s, e, in);
        break;
    case GE_TOUCH_CAL_NOTICE:
        if (--s->ticks_left_ <= 0) {
            restart(s, e);
        }
        break;
    case GE_TOUCH_CAL_DONE:
    default:
        break;
    }
}

void ge_touch_cal_scene_init(ge_touch_cal_scene_t *s, const ge_touch_cal_config_t *config)
{
    memset(s, 0, sizeof(*s));
    s->config = *config;
    s->scene = (ge_scene_t){ .name = "touch_cal", .ctx = s, .enter = scene_enter, .update = scene_update };
    s->save_rect = (touch_cal_rect_t){ BUTTON_COL_SAVE * 8, BUTTON_ROW * 8, BUTTON_COLS * 8, BUTTON_ROWS * 8 };
    s->retry_rect = (touch_cal_rect_t){ BUTTON_COL_RETRY * 8, BUTTON_ROW * 8, BUTTON_COLS * 8, BUTTON_ROWS * 8 };
}
