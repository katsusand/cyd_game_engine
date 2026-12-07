#include "m1_demo.h"

#include <stdio.h>
#include <string.h>

/* ---- assets (generated at start-up) ---------------------------------- */

#define TS 16                       /* BG tile size */
#define MAP_W 32                    /* 512 px, wraps */
#define MAP_H 15                    /* 240 px */
#define EMPTY GE_TILE_INDEX_MASK    /* index past every tileset: transparent */
#define TEXT_W (GE_SCREEN_W / 8)
#define TEXT_H (GE_SCREEN_H / 8)

enum { BANK_FAR = 0, BANK_NEAR = 1, BANK_BALL = 2, BANK_TEXT = 3, BANK_PAD = 4 };
enum { PLAYER_PAL_BASE = 128 };      /* 8bpp player uses entries 128..143 */

static uint8_t s_far_tiles[2][TS * TS / 2];
static uint8_t s_near_tiles[2][TS * TS / 2];
static uint8_t s_font_tiles[24][8 * 8 / 2];
static uint8_t s_ball_px[16 * 16 / 2];
static uint8_t s_player_px[16 * 16];
static uint8_t s_arrow_px[4][16 * 16 / 2];   /* touch pad markers: UP, DOWN, LEFT, RIGHT */

static const ge_tileset_t s_far_set = { .bpp = 4, .tile_size = TS, .count = 2, .data = &s_far_tiles[0][0] };
static const ge_tileset_t s_near_set = { .bpp = 4, .tile_size = TS, .count = 2, .data = &s_near_tiles[0][0] };
static const ge_tileset_t s_font_set = { .bpp = 4, .tile_size = 8, .count = 24, .data = &s_font_tiles[0][0] };
static const ge_image_t s_ball = { .w = 16, .h = 16, .bpp = 4, .data = s_ball_px };
static const ge_image_t s_player = { .w = 16, .h = 16, .bpp = 8, .data = s_player_px };
static const ge_image_t s_arrows[4] = {
    { .w = 16, .h = 16, .bpp = 4, .data = s_arrow_px[0] },
    { .w = 16, .h = 16, .bpp = 4, .data = s_arrow_px[1] },
    { .w = 16, .h = 16, .bpp = 4, .data = s_arrow_px[2] },
    { .w = 16, .h = 16, .bpp = 4, .data = s_arrow_px[3] },
};

static uint16_t s_far_map[MAP_W * MAP_H];
static uint16_t s_near_map[MAP_W * MAP_H];
static uint16_t s_text_map[TEXT_W * TEXT_H];

static void put4(uint8_t *tile, int size, int x, int y, uint8_t c)
{
    uint8_t *b = &tile[(y * size + x) / 2];
    *b = (x & 1) ? (uint8_t)((*b & 0xF0) | c) : (uint8_t)((*b & 0x0F) | (c << 4));
}

/* 3x5 glyphs, one row per entry, bit 2 = left column. */
static const char FONT_CHARS[] = "0123456789.: FPSAUETRK";
static const uint8_t FONT_ROWS[][5] = {
    { 7, 5, 5, 5, 7 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 }, { 7, 1, 7, 1, 7 }, { 5, 5, 7, 1, 1 },
    { 7, 4, 7, 1, 7 }, { 7, 4, 7, 5, 7 }, { 7, 1, 1, 1, 1 }, { 7, 5, 7, 5, 7 }, { 7, 5, 7, 1, 7 },
    { 0, 0, 0, 0, 2 }, { 0, 2, 0, 2, 0 }, { 0, 0, 0, 0, 0 }, { 7, 4, 6, 4, 4 }, { 6, 5, 6, 4, 4 },
    { 3, 4, 2, 1, 6 }, { 2, 5, 7, 5, 5 }, { 5, 5, 5, 5, 7 }, { 7, 4, 6, 4, 7 }, { 7, 2, 2, 2, 2 },
    { 6, 5, 6, 5, 5 }, { 5, 5, 6, 5, 5 },
};
_Static_assert(sizeof(FONT_ROWS) / sizeof(FONT_ROWS[0]) == sizeof(FONT_CHARS) - 1, "one glyph per char");

/* Mountain heights in tiles, one per map column. */
static const uint8_t MOUNTAIN_H[MAP_W] = {
    4, 4, 5, 6, 6, 5, 4, 3, 3, 4, 5, 7, 7, 6, 5, 4, 4, 3, 3, 4, 6, 7, 8, 7, 6, 5, 4, 4, 5, 5, 4, 4,
};

static void build_palette(ge_gfx_t *gfx)
{
    ge_pixel_t *p = gfx->palette;
    p[0] = ge_rgb(120, 180, 240); /* sky (backdrop) */
    p[BANK_FAR * 16 + 1] = ge_rgb(70, 90, 140);
    p[BANK_FAR * 16 + 2] = ge_rgb(220, 230, 250);
    p[BANK_NEAR * 16 + 1] = ge_rgb(150, 80, 40);
    p[BANK_NEAR * 16 + 2] = ge_rgb(110, 55, 25);
    p[BANK_NEAR * 16 + 3] = ge_rgb(60, 170, 60);
    for (int i = 1; i < 16; ++i) {
        p[BANK_BALL * 16 + i] = ge_rgb((uint8_t)(255 - i * 8), (uint8_t)(60 + i * 10), (uint8_t)(i * 12));
    }
    p[BANK_TEXT * 16 + 1] = ge_rgb(255, 255, 255);
    p[BANK_TEXT * 16 + 2] = ge_rgb(0, 0, 0);
    p[BANK_PAD * 16 + 1] = ge_rgb(235, 235, 235);
    p[BANK_PAD * 16 + 2] = ge_rgb(40, 40, 60);
    for (int i = 0; i < 16; ++i) {
        p[PLAYER_PAL_BASE + i] = ge_rgb(255, (uint8_t)(200 - i * 10), (uint8_t)(40 + i * 12));
    }
}

/* An up arrow in a 16x16 box: triangle head over a stem. */
static bool arrow_up(int x, int y)
{
    if (x < 0 || x > 15 || y < 0 || y > 15) {
        return false;
    }
    int d = x > 7 ? x - 8 : 7 - x;   /* distance from the centre line, 0..7 */
    if (y >= 2 && y <= 8) {
        return d <= y - 2;
    }
    return y >= 9 && y <= 13 && d <= 2;
}

/* dir: 0 up, 1 down, 2 left, 3 right. Body colour 1, outline colour 2. */
static bool arrow_pixel(int dir, int x, int y)
{
    switch (dir) {
    case 0: return arrow_up(x, y);
    case 1: return arrow_up(x, 15 - y);
    case 2: return arrow_up(y, x);
    default: return arrow_up(y, 15 - x);
    }
}

static void build_arrows(void)
{
    for (int dir = 0; dir < 4; ++dir) {
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x) {
                uint8_t c = 0;
                if (arrow_pixel(dir, x, y)) {
                    bool edge = !arrow_pixel(dir, x - 1, y) || !arrow_pixel(dir, x + 1, y) ||
                                !arrow_pixel(dir, x, y - 1) || !arrow_pixel(dir, x, y + 1);
                    c = edge ? 2 : 1;
                }
                put4(s_arrow_px[dir], 16, x, y, c);
            }
        }
    }
}

static void build_tiles(void)
{
    build_arrows();
    /* far 0: mountain body (with a little snow texture); far 1: "/" slope */
    for (int y = 0; y < TS; ++y) {
        for (int x = 0; x < TS; ++x) {
            put4(s_far_tiles[0], TS, x, y, ((x * 5 + y * 3) % 11 == 0) ? 2 : 1);
            put4(s_far_tiles[1], TS, x, y, (y >= TS - 1 - x) ? 1 : 0);
        }
    }
    /* near 0: bricks; near 1: grass over bricks */
    for (int y = 0; y < TS; ++y) {
        for (int x = 0; x < TS; ++x) {
            bool mortar = (y % 8 == 7) || ((x + ((y / 8) ? 4 : 0)) % 8 == 7);
            uint8_t brick = mortar ? 2 : 1;
            put4(s_near_tiles[0], TS, x, y, brick);
            put4(s_near_tiles[1], TS, x, y, y < 4 ? 3 : brick);
        }
    }
    /* font: glyph at (2,1) in white with a black shadow to the lower right */
    for (size_t g = 0; g < sizeof(FONT_ROWS) / sizeof(FONT_ROWS[0]); ++g) {
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < 3; ++c) {
                if (FONT_ROWS[g][r] & (4 >> c)) {
                    put4(s_font_tiles[g], 8, 3 + c, 2 + r, 2);
                }
            }
        }
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < 3; ++c) {
                if (FONT_ROWS[g][r] & (4 >> c)) {
                    put4(s_font_tiles[g], 8, 2 + c, 1 + r, 1);
                }
            }
        }
    }
    /* ball: shaded disc, colour by distance from the light at upper left */
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            int cx = 2 * x - 15, cy = 2 * y - 15;
            if (cx * cx + cy * cy > 15 * 15) {
                continue;
            }
            int lx = x - 5, ly = y - 5;
            int shade = 1 + (lx * lx + ly * ly) / 16;
            put4(s_ball_px, 16, x, y, (uint8_t)(shade > 15 ? 15 : shade));
        }
    }
    /* player (8bpp): a diamond with a gradient, eye on the right */
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            int d = (x > 7 ? x - 8 : 7 - x) + (y > 7 ? y - 8 : 7 - y);
            uint8_t c = (d <= 8) ? (uint8_t)(PLAYER_PAL_BASE + (y < 15 ? y : 15)) : 0;
            if (x == 11 && (y == 6 || y == 7)) {
                c = 0;
            }
            s_player_px[y * 16 + x] = c;
        }
    }
}

static void build_maps(void)
{
    for (int r = 0; r < MAP_H; ++r) {
        for (int c = 0; c < MAP_W; ++c) {
            int h = MOUNTAIN_H[c];
            int top = MAP_H - h;
            uint16_t cell = EMPTY;
            if (r > top) {
                cell = GE_TILE(0, BANK_FAR, 0);
            } else if (r == top) {
                int left = MOUNTAIN_H[(c + MAP_W - 1) % MAP_W];
                int right = MOUNTAIN_H[(c + 1) % MAP_W];
                if (left < h && right < h) {
                    cell = GE_TILE(0, BANK_FAR, 0);
                } else if (left < h) {
                    cell = GE_TILE(1, BANK_FAR, 0);
                } else if (right < h) {
                    cell = GE_TILE(1, BANK_FAR, GE_TILE_HFLIP);
                } else {
                    cell = GE_TILE(0, BANK_FAR, 0);
                }
            }
            s_far_map[r * MAP_W + c] = cell;
            s_near_map[r * MAP_W + c] = EMPTY;
        }
    }
    for (int c = 0; c < MAP_W; ++c) {
        s_near_map[13 * MAP_W + c] = GE_TILE(1, BANK_NEAR, 0);
        s_near_map[14 * MAP_W + c] = GE_TILE(0, BANK_NEAR, 0);
    }
    static const struct { int row, col, len; } platforms[] = { { 9, 5, 3 }, { 7, 18, 4 }, { 10, 26, 2 } };
    for (size_t i = 0; i < sizeof(platforms) / sizeof(platforms[0]); ++i) {
        for (int k = 0; k < platforms[i].len; ++k) {
            s_near_map[platforms[i].row * MAP_W + platforms[i].col + k] = GE_TILE(1, BANK_NEAR, 0);
        }
    }
    for (int i = 0; i < TEXT_W * TEXT_H; ++i) {
        s_text_map[i] = EMPTY;
    }
}

/* Writes text into the text layer and marks the cells for redraw. */
static void write_text(ge_engine_t *engine, int tx, int ty, const char *text)
{
    for (; *text != '\0' && tx < TEXT_W; ++text, ++tx) {
        const char *hit = strchr(FONT_CHARS, *text);
        uint16_t cell = hit != NULL ? GE_TILE(hit - FONT_CHARS, BANK_TEXT, 0) : EMPTY;
        if (s_text_map[ty * TEXT_W + tx] != cell) {
            s_text_map[ty * TEXT_W + tx] = cell;
            ge_gfx_invalidate_cell(&engine->gfx, GE_LAYER_TEXT, tx, ty);
        }
    }
}

/* ---- play scene --------------------------------------------------------- */

#define BALL_COUNT 24
#define PLAYER_SLOT BALL_COUNT
#define PAD_SLOT (PLAYER_SLOT + 1)   /* 4 arrow markers: UP, DOWN, LEFT, RIGHT */

/*
 * Touch pad: a 3x3 grid of 32 px cells at x 8..104, y 128..224. The four
 * edge-cell zones are whole rows/columns, so the corner cells lie in two
 * zones and give the diagonals (UP|LEFT and so on). The centre cell does
 * nothing. START covers the "START: PAUSE" text at the top right.
 */
static const ge_touchpad_zone_t s_pad_zones[] = {
    { 8, 128, 96, 32, GE_BTN_UP },
    { 8, 192, 96, 32, GE_BTN_DOWN },
    { 8, 128, 32, 96, GE_BTN_LEFT },
    { 72, 128, 32, 96, GE_BTN_RIGHT },
    { 200, 0, 120, 24, GE_BTN_START },
};
static const ge_touchpad_t s_pad = { s_pad_zones, (int)(sizeof(s_pad_zones) / sizeof(s_pad_zones[0])) };

/* Marker position (top-left of the 16x16 sprite) in the middle of each edge cell. */
static const int16_t PAD_MARKER_X[4] = { 48, 48, 16, 80 };
static const int16_t PAD_MARKER_Y[4] = { 136, 200, 168, 168 };

typedef struct {
    bool built;
    int dx[BALL_COUNT];
    int dy[BALL_COUNT];
    uint16_t shown_fps_x10;
} play_t;

static play_t s_play;

static void play_enter(void *ctx, ge_engine_t *engine)
{
    play_t *play = ctx;
    if (play->built) {
        return; /* back from pause: keep the game as it was */
    }
    play->built = true;
    ge_gfx_t *gfx = &engine->gfx;

    /* Also the entry point after another scene (the calibration): start from a clean picture. */
    ge_gfx_init(gfx);
    /* Registered here, not in setup: the calibration scene before us must not see the START zone
       (its top-right target lies inside it). */
    ge_engine_set_touchpad(engine, &s_pad);
    build_palette(gfx);
    build_tiles();
    build_maps();
    gfx->layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .wrap = true, .tiles = &s_far_set, .map = s_far_map, .map_w = MAP_W, .map_h = MAP_H,
    };
    gfx->layers[GE_LAYER_BG1] = (ge_layer_t){
        .enabled = true, .wrap = true, .tiles = &s_near_set, .map = s_near_map, .map_w = MAP_W, .map_h = MAP_H,
    };
    gfx->layers[GE_LAYER_TEXT] = (ge_layer_t){
        .enabled = true, .tiles = &s_font_set, .map = s_text_map, .map_w = TEXT_W, .map_h = TEXT_H,
    };

    for (int i = 0; i < BALL_COUNT; ++i) {
        gfx->sprites[i] = (ge_sprite_t){
            .x = (int16_t)((i * 53) % (GE_SCREEN_W - 16)),
            .y = (int16_t)((i * 37) % (GE_SCREEN_H - 48)),
            .image = &s_ball,
            .bank = BANK_BALL,
            .flags = (uint8_t)(GE_SPRITE_VISIBLE | ((i % 3 == 0) ? GE_SPRITE_BEHIND_BG1 : 0)),
        };
        play->dx[i] = (i % 3) + 1;
        play->dy[i] = ((i % 2) ? 1 : -1) * ((i % 4) + 1);
    }
    gfx->sprites[PLAYER_SLOT] = (ge_sprite_t){
        .x = 40, .y = 180, .image = &s_player, .flags = GE_SPRITE_VISIBLE,
    };
    for (int i = 0; i < 4; ++i) {
        gfx->sprites[PAD_SLOT + i] = (ge_sprite_t){
            .x = PAD_MARKER_X[i], .y = PAD_MARKER_Y[i], .image = &s_arrows[i], .bank = BANK_PAD,
            .flags = GE_SPRITE_VISIBLE,
        };
    }
    write_text(engine, 1, 1, "FPS 0.0");
    write_text(engine, 26, 1, "START: PAUSE");
}

static const ge_scene_t *pause_scene(void);

static void play_update(void *ctx, ge_engine_t *engine, const ge_input_t *in)
{
    play_t *play = ctx;
    ge_gfx_t *gfx = &engine->gfx;

    gfx->layers[GE_LAYER_BG0].scroll_x += 1;
    gfx->layers[GE_LAYER_BG1].scroll_x += 3;

    for (int i = 0; i < BALL_COUNT; ++i) {
        ge_sprite_t *s = &gfx->sprites[i];
        /* Turn back only when heading out, so a ball outside the box (as at
           start-up) walks back in instead of flipping every tick. */
        if ((s->x <= 0 && play->dx[i] < 0) || (s->x >= GE_SCREEN_W - 16 && play->dx[i] > 0)) {
            play->dx[i] = -play->dx[i];
        }
        if ((s->y <= 16 && play->dy[i] < 0) || (s->y >= GE_SCREEN_H - 48 && play->dy[i] > 0)) {
            play->dy[i] = -play->dy[i];
        }
        s->x = (int16_t)(s->x + play->dx[i]);
        s->y = (int16_t)(s->y + play->dy[i]);
    }

    ge_sprite_t *player = &gfx->sprites[PLAYER_SLOT];
    if ((in->held & GE_BTN_LEFT) && player->x > 0) {
        player->x -= 2;
        player->flags |= GE_SPRITE_HFLIP;
    }
    if ((in->held & GE_BTN_RIGHT) && player->x < GE_SCREEN_W - 16) {
        player->x += 2;
        player->flags &= (uint8_t)~GE_SPRITE_HFLIP;
    }
    if ((in->held & GE_BTN_UP) && player->y > 16) {
        player->y -= 2;
    }
    if ((in->held & GE_BTN_DOWN) && player->y < GE_SCREEN_H - 48) {
        player->y += 2;
    }

    if (play->shown_fps_x10 != engine->stats.fps_x10) {
        play->shown_fps_x10 = engine->stats.fps_x10;
        char text[16];
        snprintf(text, sizeof(text), "FPS %u.%u  ", (unsigned)(play->shown_fps_x10 / 10),
                 (unsigned)(play->shown_fps_x10 % 10));
        write_text(engine, 1, 1, text);
    }

    if (in->pressed & GE_BTN_START) {
        ge_engine_push(engine, pause_scene());
    }
}

static const ge_scene_t s_play_scene = {
    .name = "play", .ctx = &s_play, .enter = play_enter, .update = play_update,
};

/* ---- pause scene -------------------------------------------------------- */

typedef struct {
    ge_pixel_t saved[GE_PALETTE_SIZE];
} pause_t;

static pause_t s_pause;

/* Halves a bus-order RGB565 colour. */
static ge_pixel_t darken(ge_pixel_t p)
{
    uint16_t v = (uint16_t)((p >> 8) | (p << 8));
    v = (uint16_t)((v >> 1) & 0x7BEF);
    return (ge_pixel_t)((v >> 8) | (v << 8));
}

static void pause_enter(void *ctx, ge_engine_t *engine)
{
    pause_t *pause = ctx;
    memcpy(pause->saved, engine->gfx.palette, sizeof(pause->saved));
    for (int i = 0; i < GE_PALETTE_SIZE; ++i) {
        /* The pad stays touchable while paused, so its markers keep their colour. */
        if (i / 16 != BANK_TEXT && i / 16 != BANK_PAD) {
            engine->gfx.palette[i] = darken(engine->gfx.palette[i]);
        }
    }
    write_text(engine, 17, 14, "PAUSE");
}

static void pause_update(void *ctx, ge_engine_t *engine, const ge_input_t *in)
{
    (void)ctx;
    if (in->pressed & GE_BTN_START) {
        ge_engine_pop(engine);
    }
}

static void pause_leave(void *ctx, ge_engine_t *engine)
{
    pause_t *pause = ctx;
    memcpy(engine->gfx.palette, pause->saved, sizeof(pause->saved));
    write_text(engine, 17, 14, "     ");
}

static const ge_scene_t s_pause_scene = {
    .name = "pause", .ctx = &s_pause, .enter = pause_enter, .update = pause_update, .leave = pause_leave,
};

static const ge_scene_t *pause_scene(void)
{
    return &s_pause_scene;
}

void m1_demo_setup(ge_engine_t *engine)
{
    (void)engine;
    memset(&s_play, 0, sizeof(s_play));
}

const ge_scene_t *m1_demo_scene(void)
{
    return &s_play_scene;
}

void m1_demo_start(ge_engine_t *engine)
{
    m1_demo_setup(engine);
    ge_engine_start(engine, &s_play_scene);
}
