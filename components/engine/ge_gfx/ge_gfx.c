#include "ge_gfx.h"

#include <string.h>

/* The compositor runs for every pixel; keep it in IRAM on the device. */
#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define GE_HOT IRAM_ATTR
#else
#define GE_HOT
#endif

#define ALL_STRIPS ((uint32_t)((1u << GE_STRIP_COUNT) - 1u))

_Static_assert(GE_SCREEN_H % GE_STRIP_H == 0, "strips must tile the screen");
_Static_assert(GE_STRIP_COUNT <= 32, "strip mask is 32 bits");

void ge_gfx_init(ge_gfx_t *gfx)
{
    memset(gfx, 0, sizeof(*gfx));
    gfx->invalid_strips_ = ALL_STRIPS;
}

void ge_gfx_invalidate_all(ge_gfx_t *gfx)
{
    gfx->invalid_strips_ = ALL_STRIPS;
}

static uint32_t strips_for_rows(int y, int h)
{
    int top = y < 0 ? 0 : y;
    int bottom = (y + h) > GE_SCREEN_H ? GE_SCREEN_H : (y + h);
    if (h <= 0 || top >= bottom) {
        return 0;
    }
    uint32_t mask = 0;
    for (int s = top / GE_STRIP_H; s <= (bottom - 1) / GE_STRIP_H; ++s) {
        mask |= 1u << s;
    }
    return mask;
}

static uint32_t strips_for_rect(int x, int y, int w, int h)
{
    if (w <= 0 || x >= GE_SCREEN_W || x + w <= 0) {
        return 0;
    }
    return strips_for_rows(y, h);
}

void ge_gfx_invalidate_rect(ge_gfx_t *gfx, int x, int y, int w, int h)
{
    gfx->invalid_strips_ |= strips_for_rect(x, y, w, h);
}

static int32_t floor_mod(int32_t a, int32_t m)
{
    int32_t r = a % m;
    return r < 0 ? r + m : r;
}

void ge_gfx_invalidate_cell(ge_gfx_t *gfx, ge_layer_id_t id, int tx, int ty)
{
    (void)tx; /* strips span the full width, so only the row matters */
    const ge_layer_t *layer = &gfx->layers[id];
    if (!layer->enabled || layer->tiles == NULL) {
        return;
    }
    int ts = layer->tiles->tile_size;
    int32_t y = (int32_t)ty * ts - layer->scroll_y;
    if (!layer->wrap) {
        gfx->invalid_strips_ |= strips_for_rows(y, ts);
        return;
    }
    /* A wrapped map repeats every period rows; mark every copy on screen. */
    int32_t period = (int32_t)layer->map_h * ts;
    if (period <= 0) {
        return;
    }
    for (int32_t first = floor_mod(y, period) - period; first < GE_SCREEN_H; first += period) {
        gfx->invalid_strips_ |= strips_for_rows(first, ts);
    }
}

static bool layer_equal(const ge_layer_t *a, const ge_layer_t *b)
{
    return a->enabled == b->enabled && a->wrap == b->wrap && a->tiles == b->tiles && a->map == b->map &&
           a->map_w == b->map_w && a->map_h == b->map_h && a->scroll_x == b->scroll_x &&
           a->scroll_y == b->scroll_y;
}

static bool sprite_equal(const ge_sprite_t *a, const ge_sprite_t *b)
{
    return a->x == b->x && a->y == b->y && a->image == b->image && a->bank == b->bank && a->flags == b->flags;
}

static uint32_t sprite_strips(const ge_sprite_t *s)
{
    if (!(s->flags & GE_SPRITE_VISIBLE) || s->image == NULL) {
        return 0;
    }
    return strips_for_rect(s->x, s->y, s->image->w, s->image->h);
}

uint32_t ge_gfx_begin_frame(ge_gfx_t *gfx)
{
    uint32_t mask = gfx->invalid_strips_;

    if (mask != ALL_STRIPS) {
        if (memcmp(gfx->palette, gfx->shown_palette_, sizeof(gfx->palette)) != 0) {
            mask = ALL_STRIPS;
        }
    }
    if (mask != ALL_STRIPS) {
        for (int i = 0; i < GE_LAYER_COUNT; ++i) {
            if (!layer_equal(&gfx->layers[i], &gfx->shown_layers_[i])) {
                mask = ALL_STRIPS;
                break;
            }
        }
    }
    if (mask != ALL_STRIPS) {
        for (int i = 0; i < GE_MAX_SPRITES; ++i) {
            if (!sprite_equal(&gfx->sprites[i], &gfx->shown_sprites_[i])) {
                mask |= sprite_strips(&gfx->sprites[i]) | sprite_strips(&gfx->shown_sprites_[i]);
            }
        }
    }

    memcpy(gfx->shown_palette_, gfx->palette, sizeof(gfx->palette));
    memcpy(gfx->shown_layers_, gfx->layers, sizeof(gfx->layers));
    memcpy(gfx->shown_sprites_, gfx->sprites, sizeof(gfx->sprites));
    gfx->invalid_strips_ = 0;
    return mask;
}

/* Colour index of pixel (px, py) of a tile or image row, 0 = transparent. */
static inline uint8_t fetch_index(const uint8_t *row, int bpp, int px)
{
    if (bpp == 8) {
        return row[px];
    }
    uint8_t byte = row[px >> 1];
    return (px & 1) ? (uint8_t)(byte & 0x0F) : (uint8_t)(byte >> 4);
}

static GE_HOT void draw_layer(const ge_gfx_t *gfx, const ge_layer_t *layer, int y0, ge_pixel_t *out)
{
    const ge_tileset_t *tiles = layer->tiles;
    if (!layer->enabled || tiles == NULL || layer->map == NULL || layer->map_w == 0 || layer->map_h == 0) {
        return;
    }
    const int ts = tiles->tile_size;
    const int bpp = tiles->bpp;
    const int tile_bytes = ts * ts * bpp / 8;
    const int row_bytes = ts * bpp / 8;
    const int32_t width_px = (int32_t)layer->map_w * ts;
    const int32_t height_px = (int32_t)layer->map_h * ts;

    for (int row = 0; row < GE_STRIP_H; ++row) {
        int32_t wy = y0 + row + layer->scroll_y;
        if (layer->wrap) {
            wy = floor_mod(wy, height_px);
        } else if (wy < 0 || wy >= height_px) {
            continue;
        }
        const uint16_t *map_row = &layer->map[(wy / ts) * layer->map_w];
        const int py = wy % ts;
        ge_pixel_t *dst = out + row * GE_SCREEN_W;

        int x = 0;
        int32_t wx = layer->scroll_x;
        while (x < GE_SCREEN_W) {
            int32_t mx = wx;
            if (layer->wrap) {
                mx = floor_mod(wx, width_px);
            }
            int px = (int)floor_mod(mx, ts);
            int span = ts - px;
            if (span > GE_SCREEN_W - x) {
                span = GE_SCREEN_W - x;
            }
            if (mx >= 0 && mx < width_px) {
                uint16_t cell = map_row[mx / ts];
                unsigned index = cell & GE_TILE_INDEX_MASK;
                if (index < tiles->count) {
                    int ty = (cell & GE_TILE_VFLIP) ? (ts - 1 - py) : py;
                    const uint8_t *src = tiles->data + (size_t)index * tile_bytes + (size_t)ty * row_bytes;
                    const ge_pixel_t *pal =
                        (bpp == 4) ? &gfx->palette[(cell >> GE_TILE_BANK_SHIFT) * 16] : gfx->palette;
                    bool hflip = (cell & GE_TILE_HFLIP) != 0;
                    for (int i = 0; i < span; ++i) {
                        int tx = px + i;
                        uint8_t c = fetch_index(src, bpp, hflip ? (ts - 1 - tx) : tx);
                        if (c != 0) {
                            dst[x + i] = pal[c];
                        }
                    }
                }
            } else if (mx < 0) {
                /* Left of an unwrapped map: skip to its first column. */
                span = (int)(-mx) < (GE_SCREEN_W - x) ? (int)(-mx) : (GE_SCREEN_W - x);
            }
            x += span;
            wx += span;
        }
    }
}

static GE_HOT void draw_sprite(const ge_gfx_t *gfx, const ge_sprite_t *s, int y0, ge_pixel_t *out)
{
    const ge_image_t *img = s->image;
    int top = s->y > y0 ? s->y : y0;
    int bottom = (s->y + img->h) < (y0 + GE_STRIP_H) ? (s->y + img->h) : (y0 + GE_STRIP_H);
    int left = s->x > 0 ? s->x : 0;
    int right = (s->x + img->w) < GE_SCREEN_W ? (s->x + img->w) : GE_SCREEN_W;
    if (top >= bottom || left >= right) {
        return;
    }
    const int bpp = img->bpp;
    const int stride = (img->w * bpp + 7) / 8;
    const ge_pixel_t *pal = (bpp == 4) ? &gfx->palette[(s->bank & 0x0F) * 16] : gfx->palette;
    const bool hflip = (s->flags & GE_SPRITE_HFLIP) != 0;
    const bool vflip = (s->flags & GE_SPRITE_VFLIP) != 0;

    for (int y = top; y < bottom; ++y) {
        int iy = y - s->y;
        if (vflip) {
            iy = img->h - 1 - iy;
        }
        const uint8_t *src = img->data + (size_t)iy * stride;
        ge_pixel_t *dst = out + (y - y0) * GE_SCREEN_W;
        for (int x = left; x < right; ++x) {
            int ix = x - s->x;
            uint8_t c = fetch_index(src, bpp, hflip ? (img->w - 1 - ix) : ix);
            if (c != 0) {
                dst[x] = pal[c];
            }
        }
    }
}

static void draw_sprites(const ge_gfx_t *gfx, bool behind_bg1, int y0, ge_pixel_t *out)
{
    for (int i = 0; i < GE_MAX_SPRITES; ++i) {
        const ge_sprite_t *s = &gfx->sprites[i];
        if (!(s->flags & GE_SPRITE_VISIBLE) || s->image == NULL) {
            continue;
        }
        if (((s->flags & GE_SPRITE_BEHIND_BG1) != 0) != behind_bg1) {
            continue;
        }
        if (s->y >= y0 + GE_STRIP_H || s->y + s->image->h <= y0) {
            continue;
        }
        draw_sprite(gfx, s, y0, out);
    }
}

void ge_gfx_render_strip(const ge_gfx_t *gfx, int strip, ge_pixel_t *out)
{
    const int y0 = strip * GE_STRIP_H;
    const ge_pixel_t backdrop = gfx->palette[0];
    for (int i = 0; i < GE_STRIP_PIXELS; ++i) {
        out[i] = backdrop;
    }
    draw_layer(gfx, &gfx->layers[GE_LAYER_BG0], y0, out);
    draw_sprites(gfx, true, y0, out);
    draw_layer(gfx, &gfx->layers[GE_LAYER_BG1], y0, out);
    draw_sprites(gfx, false, y0, out);
    draw_layer(gfx, &gfx->layers[GE_LAYER_TEXT], y0, out);
}
