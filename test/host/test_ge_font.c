/* ge_font: glyph pixels as the compositor draws them, and the text API. */

#include <string.h>
#include "ge_font.h"
#include "test_support.h"

static ge_gfx_t gfx;
static ge_font_t font;
static uint16_t map[40 * 30];
static ge_pixel_t strip[GE_STRIP_PIXELS];

#define BG ge_rgb(1, 2, 3)
#define FG ge_rgb(255, 255, 255)

static void setup(void)
{
    ge_gfx_init(&gfx);
    ge_font_init(&font);
    gfx.palette[0] = BG;
    gfx.palette[1 * 16 + 1] = FG;
    gfx.palette[2 * 16 + 1] = ge_rgb(255, 0, 0);
    ge_font_setup_layer(&gfx, &font, map, 40, 30);
}

/* Expects the 8x8 cell at (cx, 0) of strip 0 to show `rows` ('X' lit); the 8th row and 3 right columns are empty. */
static void expect_cell(int cx, const char *const rows[7], ge_pixel_t lit)
{
    ge_gfx_begin_frame(&gfx);
    ge_gfx_render_strip(&gfx, 0, strip);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            bool on = y < 7 && x < 5 && rows[y][x] == 'X';
            ge_pixel_t got = strip[y * GE_SCREEN_W + cx * 8 + x];
            if (got != (on ? lit : BG)) {
                fprintf(stderr, "cell %d pixel (%d,%d) wrong\n", cx, x, y);
                ++g_failures;
            }
        }
    }
}

static void test_glyph_pixels(void)
{
    static const char *const I[7] = { ".XXX.", "..X..", "..X..", "..X..", "..X..", "..X..", ".XXX." };
    static const char *const ZERO[7] = { ".XXX.", "X...X", "X..XX", "X.X.X", "XX..X", "X...X", ".XXX." };
    static const char *const SPACE[7] = { ".....", ".....", ".....", ".....", ".....", ".....", "....." };
    setup();
    ge_font_print(&gfx, map, 0, 0, "I0 ", 1);
    expect_cell(0, I, FG);
    expect_cell(1, ZERO, FG);
    expect_cell(2, SPACE, FG);
}

static void test_bank_picks_colour(void)
{
    static const char *const T[7] = { "XXXXX", "..X..", "..X..", "..X..", "..X..", "..X..", "..X.." };
    setup();
    ge_font_print(&gfx, map, 3, 0, "t", 2); /* lowercase draws as T */
    expect_cell(3, T, ge_rgb(255, 0, 0));
}

static void test_cells_and_clip(void)
{
    CHECK_EQ_INT(ge_font_cell('a', 1), ge_font_cell('A', 1));
    CHECK_EQ_INT(ge_font_cell('~', 1), ge_font_cell('?', 1));
    CHECK_EQ_INT(ge_font_cell('\n', 0), ge_font_cell('?', 0));
    CHECK_EQ_INT(ge_font_cell(' ', 0) & GE_TILE_INDEX_MASK, 0);
    CHECK_EQ_INT(ge_font_cell('A', 0) & GE_TILE_INDEX_MASK, 'A' - 0x20);
    CHECK_EQ_INT(ge_font_cell('_', 0) & GE_TILE_INDEX_MASK, 63);

    setup();
    ge_font_print(&gfx, map, 38, 0, "ABCD", 1);           /* clips at the right edge */
    ge_font_print(&gfx, map, 0, 30, "X", 1);              /* row out of range */
    ge_font_print(&gfx, map, 0, -1, "X", 1);
    ge_font_print(&gfx, map, -2, 1, "XYZ", 1);            /* left part clipped */
    CHECK_EQ_INT(map[38], ge_font_cell('A', 1));
    CHECK_EQ_INT(map[39], ge_font_cell('B', 1));
    CHECK_EQ_INT(map[40 + 0], ge_font_cell('Z', 1));
    CHECK_EQ_INT(map[29 * 40], ge_font_cell(' ', 0));

    ge_font_clear(&gfx, map);
    CHECK_EQ_INT(map[38], ge_font_cell(' ', 0));
    CHECK_EQ_INT(map[40], ge_font_cell(' ', 0));
}

int main(void)
{
    RUN(test_glyph_pixels);
    RUN(test_bank_picks_colour);
    RUN(test_cells_and_clip);
    return g_failures == 0 ? 0 : 1;
}
