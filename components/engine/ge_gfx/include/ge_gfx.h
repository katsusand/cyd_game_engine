#pragma once

/*
 * ge_gfx: layer state and strip compositor.
 *
 * Pure C with no ESP-IDF dependency, so the same code runs on the device,
 * in the simulator and in host tests.
 *
 * Draw order, back to front:
 *   backdrop (palette[0]), BG0, sprites with GE_SPRITE_BEHIND_BG1, BG1,
 *   other sprites, TEXT. Among sprites a higher slot is drawn on top.
 *
 * Colour index 0 of a tile or sprite pixel is transparent in every layer.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GE_SCREEN_W 320
#define GE_SCREEN_H 240
#define GE_STRIP_H 16
#define GE_STRIP_COUNT (GE_SCREEN_H / GE_STRIP_H)
#define GE_STRIP_PIXELS (GE_SCREEN_W * GE_STRIP_H)
#define GE_MAX_SPRITES 64
#define GE_PALETTE_SIZE 256

/* RGB565 with the bytes swapped (big-endian), as the LCD bus takes it. */
typedef uint16_t ge_pixel_t;

static inline ge_pixel_t ge_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t v = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    return (ge_pixel_t)((v >> 8) | (v << 8));
}

/*
 * Tiles are square (tile_size 8 or 16), stored one after another, rows top
 * to bottom. 4bpp packs two pixels per byte, the left pixel in the high
 * nibble. A tile takes tile_size * tile_size * bpp / 8 bytes.
 */
typedef struct {
    uint8_t bpp;        /* 4 or 8 */
    uint8_t tile_size;  /* 8 or 16 */
    uint16_t count;
    const uint8_t *data;
} ge_tileset_t;

/* A sprite image. Rows are (w * bpp + 7) / 8 bytes; 4bpp as in tiles. */
typedef struct {
    uint16_t w;
    uint16_t h;
    uint8_t bpp;        /* 4 or 8 */
    const uint8_t *data;
} ge_image_t;

/*
 * A map cell. With 4bpp tiles the bank picks palette entries
 * bank * 16 .. bank * 16 + 15. 8bpp tiles ignore the bank.
 */
#define GE_TILE_INDEX_MASK 0x03FFu
#define GE_TILE_HFLIP 0x0400u
#define GE_TILE_VFLIP 0x0800u
#define GE_TILE_BANK_SHIFT 12
#define GE_TILE(index, bank, flags) \
    ((uint16_t)(((index) & GE_TILE_INDEX_MASK) | (flags) | ((unsigned)(bank) << GE_TILE_BANK_SHIFT)))

typedef enum {
    GE_LAYER_BG0 = 0,
    GE_LAYER_BG1,
    GE_LAYER_TEXT,
    GE_LAYER_COUNT,
} ge_layer_id_t;

/*
 * A tilemap layer. The screen pixel (x, y) shows map pixel
 * (x + scroll_x, y + scroll_y). With wrap the map repeats in both
 * directions; without it, pixels outside the map are transparent.
 * Cells whose index is past tiles->count are transparent.
 */
typedef struct {
    bool enabled;
    bool wrap;
    const ge_tileset_t *tiles;
    const uint16_t *map;   /* map_w * map_h cells, row-major */
    uint16_t map_w;
    uint16_t map_h;
    int32_t scroll_x;
    int32_t scroll_y;
} ge_layer_t;

#define GE_SPRITE_VISIBLE 0x01u
#define GE_SPRITE_HFLIP 0x02u
#define GE_SPRITE_VFLIP 0x04u
#define GE_SPRITE_BEHIND_BG1 0x08u

typedef struct {
    int16_t x;
    int16_t y;
    const ge_image_t *image;
    uint8_t bank;    /* palette bank 0..15 for 4bpp images */
    uint8_t flags;
} ge_sprite_t;

/*
 * The whole picture. Games write palette, layers and sprites directly.
 *
 * Changes to these fields are found by ge_gfx_begin_frame(). Changes to the
 * data they point at (map cells, tile or image pixels) are not: call
 * ge_gfx_invalidate_*() for those.
 */
typedef struct {
    ge_pixel_t palette[GE_PALETTE_SIZE];
    ge_layer_t layers[GE_LAYER_COUNT];
    ge_sprite_t sprites[GE_MAX_SPRITES];

    /* Private: what the screen showed after the last frame. */
    ge_pixel_t shown_palette_[GE_PALETTE_SIZE];
    ge_layer_t shown_layers_[GE_LAYER_COUNT];
    ge_sprite_t shown_sprites_[GE_MAX_SPRITES];
    uint32_t invalid_strips_;
} ge_gfx_t;

/* Clears everything (all layers off, no sprites, black palette). */
void ge_gfx_init(ge_gfx_t *gfx);

void ge_gfx_invalidate_all(ge_gfx_t *gfx);
void ge_gfx_invalidate_rect(ge_gfx_t *gfx, int x, int y, int w, int h);
/* Marks where map cell (tx, ty) of a layer appears with the current scroll. */
void ge_gfx_invalidate_cell(ge_gfx_t *gfx, ge_layer_id_t layer, int tx, int ty);

/*
 * Decides which strips must be redrawn for the current state, and records
 * the state as shown. Returns a bit mask, bit i = strip i
 * (rows i * GE_STRIP_H .. i * GE_STRIP_H + GE_STRIP_H - 1).
 * The first call after ge_gfx_init() returns every strip.
 */
uint32_t ge_gfx_begin_frame(ge_gfx_t *gfx);

/* Composes strip `strip` (0 .. GE_STRIP_COUNT-1) into out[GE_STRIP_PIXELS]. */
void ge_gfx_render_strip(const ge_gfx_t *gfx, int strip, ge_pixel_t *out);

#ifdef __cplusplus
}
#endif
