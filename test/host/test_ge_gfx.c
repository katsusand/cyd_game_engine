/* ge_gfx: what the compositor draws, and which strips it says changed. */

#include <string.h>
#include "ge_gfx.h"
#include "test_support.h"

static ge_gfx_t g;
static ge_pixel_t strip[GE_STRIP_PIXELS];
static ge_pixel_t screen[GE_SCREEN_W * GE_SCREEN_H];

static void render_all(void)
{
    for (int s = 0; s < GE_STRIP_COUNT; ++s) {
        ge_gfx_render_strip(&g, s, strip);
        memcpy(&screen[s * GE_STRIP_PIXELS], strip, sizeof(strip));
    }
}

static ge_pixel_t px(int x, int y)
{
    return screen[y * GE_SCREEN_W + x];
}

/* Palette entries are their own index so a pixel says which entry it came from. */
static void setup(void)
{
    ge_gfx_init(&g);
    for (int i = 0; i < GE_PALETTE_SIZE; ++i) {
        g.palette[i] = (ge_pixel_t)(0x1000 + i);
    }
}

#define PAL(i) ((ge_pixel_t)(0x1000 + (i)))

/* 8x8 4bpp tiles. Tile 0: pixel (x, y) = colour 1 + x (left half) or 0 (right
   half, transparent). Tile 1: all colour 5. */
static uint8_t tiles4[2][32];
static const ge_tileset_t tileset4 = { .bpp = 4, .tile_size = 8, .count = 2, .data = &tiles4[0][0] };

static void make_tiles4(void)
{
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; x += 2) {
            uint8_t left = x < 4 ? (uint8_t)(1 + x) : 0;
            uint8_t right = (x + 1) < 4 ? (uint8_t)(2 + x) : 0;
            tiles4[0][y * 4 + x / 2] = (uint8_t)((left << 4) | right);
            tiles4[1][y * 4 + x / 2] = 0x55;
        }
    }
}

static void test_backdrop(void)
{
    setup();
    render_all();
    CHECK_EQ_INT(px(0, 0), PAL(0));
    CHECK_EQ_INT(px(319, 239), PAL(0));
}

static void test_4bpp_tile_bank_and_transparency(void)
{
    setup();
    make_tiles4();
    static uint16_t map[1] = { GE_TILE(0, 2, 0) };
    g.layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .tiles = &tileset4, .map = map, .map_w = 1, .map_h = 1,
    };
    render_all();
    CHECK_EQ_INT(px(0, 0), PAL(2 * 16 + 1));
    CHECK_EQ_INT(px(3, 5), PAL(2 * 16 + 4));
    CHECK_EQ_INT(px(4, 0), PAL(0)); /* index 0: backdrop shows */
    CHECK_EQ_INT(px(8, 0), PAL(0)); /* outside a 1x1 unwrapped map */
    CHECK_EQ_INT(px(0, 8), PAL(0));
}

static void test_tile_flip(void)
{
    setup();
    make_tiles4();
    static uint16_t map[1] = { GE_TILE(0, 0, GE_TILE_HFLIP) };
    g.layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .tiles = &tileset4, .map = map, .map_w = 1, .map_h = 1,
    };
    render_all();
    CHECK_EQ_INT(px(7, 0), PAL(1));
    CHECK_EQ_INT(px(4, 0), PAL(4));
    CHECK_EQ_INT(px(3, 0), PAL(0));
}

static void test_8bpp_tile_and_wrap_scroll(void)
{
    setup();
    static uint8_t tiles8[2][64];
    memset(tiles8[0], 7, sizeof(tiles8[0]));
    memset(tiles8[1], 9, sizeof(tiles8[1]));
    static const ge_tileset_t ts8 = { .bpp = 8, .tile_size = 8, .count = 2, .data = &tiles8[0][0] };
    /* 2x1 map: tile 0 then tile 1, repeating. */
    static uint16_t map[2] = { GE_TILE(0, 3, 0), GE_TILE(1, 3, 0) };
    g.layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .wrap = true, .tiles = &ts8, .map = map, .map_w = 2, .map_h = 1,
        .scroll_x = -3, .scroll_y = 100,
    };
    render_all();
    /* screen x 0 = map x -3 = 13 (wrapped), in tile 1 */
    CHECK_EQ_INT(px(0, 0), PAL(9));
    CHECK_EQ_INT(px(3, 0), PAL(7));   /* map x 0 */
    CHECK_EQ_INT(px(11, 7), PAL(9));  /* map x 8 */
    CHECK_EQ_INT(px(19, 239), PAL(7)); /* map x 16 = 0 again; 8bpp ignores bank */
}

static void test_unwrapped_negative_scroll(void)
{
    setup();
    make_tiles4();
    static uint16_t map[1] = { GE_TILE(1, 0, 0) };
    g.layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .tiles = &tileset4, .map = map, .map_w = 1, .map_h = 1,
        .scroll_x = -20, .scroll_y = -16,
    };
    render_all();
    CHECK_EQ_INT(px(19, 16), PAL(0));
    CHECK_EQ_INT(px(20, 16), PAL(5));
    CHECK_EQ_INT(px(27, 23), PAL(5));
    CHECK_EQ_INT(px(28, 16), PAL(0));
    CHECK_EQ_INT(px(20, 15), PAL(0));
}

static uint8_t sprite4[4 * 4 / 2];
static const ge_image_t image4 = { .w = 4, .h = 4, .bpp = 4, .data = sprite4 };

/* 4x4 sprite: every row is colours 1, 2, 3, 0 (last column transparent). */
static void make_sprite4(void)
{
    for (int r = 0; r < 4; ++r) {
        sprite4[r * 2 + 0] = 0x12;
        sprite4[r * 2 + 1] = 0x30;
    }
}

static void test_sprite_clip_and_flip(void)
{
    setup();
    make_sprite4();
    g.sprites[0] = (ge_sprite_t){ .x = -1, .y = 14, .image = &image4, .bank = 1, .flags = GE_SPRITE_VISIBLE };
    g.sprites[1] = (ge_sprite_t){
        .x = 318, .y = 238, .image = &image4, .flags = GE_SPRITE_VISIBLE | GE_SPRITE_HFLIP,
    };
    render_all();
    /* Sprite 0 crosses the strip 0/1 boundary and the left edge. */
    CHECK_EQ_INT(px(0, 14), PAL(16 + 2));
    CHECK_EQ_INT(px(1, 17), PAL(16 + 3));
    CHECK_EQ_INT(px(2, 15), PAL(0));
    /* Sprite 1, flipped: columns 0,3,2,1 -> on screen x 318 = colour 0, 319 = 3. */
    CHECK_EQ_INT(px(318, 238), PAL(0));
    CHECK_EQ_INT(px(319, 239), PAL(3));
}

static void test_layer_order(void)
{
    setup();
    make_tiles4();
    make_sprite4();
    static uint16_t bg1_map[1] = { GE_TILE(1, 0, 0) }; /* colour 5, opaque */
    g.layers[GE_LAYER_BG1] = (ge_layer_t){
        .enabled = true, .tiles = &tileset4, .map = bg1_map, .map_w = 1, .map_h = 1,
    };
    g.sprites[0] = (ge_sprite_t){
        .x = 0, .y = 0, .image = &image4, .flags = GE_SPRITE_VISIBLE | GE_SPRITE_BEHIND_BG1,
    };
    g.sprites[1] = (ge_sprite_t){ .x = 4, .y = 0, .image = &image4, .flags = GE_SPRITE_VISIBLE };
    g.sprites[2] = (ge_sprite_t){ .x = 5, .y = 0, .image = &image4, .bank = 2, .flags = GE_SPRITE_VISIBLE };
    render_all();
    CHECK_EQ_INT(px(0, 0), PAL(5));       /* behind BG1 */
    CHECK_EQ_INT(px(4, 0), PAL(1));       /* in front of BG1 */
    CHECK_EQ_INT(px(5, 0), PAL(32 + 1));  /* higher slot on top */
}

static void test_dirty_strips(void)
{
    setup();
    make_sprite4();
    const uint32_t all = (1u << GE_STRIP_COUNT) - 1u;
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), all);
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), 0);

    g.sprites[3] = (ge_sprite_t){ .x = 10, .y = 20, .image = &image4, .flags = GE_SPRITE_VISIBLE };
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), 1u << 1);

    g.sprites[3].y = 46; /* rows 46..49: strips 2 and 3; it left strip 1 */
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), (1u << 1) | (1u << 2) | (1u << 3));

    g.sprites[3].x = 400; /* off screen: only where it was */
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), (1u << 2) | (1u << 3));

    g.palette[200] = 1;
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), all);

    g.layers[GE_LAYER_BG0].scroll_x = 1;
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), all);

    ge_gfx_invalidate_rect(&g, 0, 239, 1, 1);
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), 1u << 14);
    ge_gfx_invalidate_rect(&g, -10, 0, 5, 5); /* fully left of the screen */
    CHECK_EQ_INT(ge_gfx_begin_frame(&g), 0);
}

static void test_invalidate_cell_wrapped(void)
{
    setup();
    make_tiles4();
    static uint16_t map[4 * 4];
    g.layers[GE_LAYER_BG0] = (ge_layer_t){
        .enabled = true, .wrap = true, .tiles = &tileset4, .map = map, .map_w = 4, .map_h = 4,
        .scroll_y = 4,
    };
    ge_gfx_begin_frame(&g);
    /* Map is 32 px tall; row 0 shows at y -4, 28, 60, ... 220. */
    ge_gfx_invalidate_cell(&g, GE_LAYER_BG0, 0, 0);
    uint32_t mask = ge_gfx_begin_frame(&g);
    CHECK_EQ_INT(mask & 1u, 1u);          /* y 0..3 */
    CHECK_EQ_INT(mask & (1u << 1), 1u << 1); /* y 28..35 crosses into strip 2 */
    CHECK_EQ_INT(mask & (1u << 2), 1u << 2);
    CHECK_EQ_INT(mask & (1u << 13), 1u << 13); /* y 220..227 */
}

int main(void)
{
    RUN(test_backdrop);
    RUN(test_4bpp_tile_bank_and_transparency);
    RUN(test_tile_flip);
    RUN(test_8bpp_tile_and_wrap_scroll);
    RUN(test_unwrapped_negative_scroll);
    RUN(test_sprite_clip_and_flip);
    RUN(test_layer_order);
    RUN(test_dirty_strips);
    RUN(test_invalidate_cell_wrapped);
    return g_failures == 0 ? 0 : 1;
}
