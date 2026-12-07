#pragma once

/*
 * cyd_lcd: the CYD TFT panel as a pixel sink for strip rendering.
 *
 * Only the panel setup (LovyanGFX LGFX_CYD) and the bus transfer live here.
 * Composition happens in the engine; this component just sends rectangles of
 * ready-made pixels, optionally with SPI DMA.
 *
 * Concurrency: every function must be called from one task (the game task).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CYD_LCD_WIDTH 320
#define CYD_LCD_HEIGHT 240

/*
 * One pixel as it goes on the bus: RGB565 with the bytes swapped
 * (big-endian), so a buffer can be sent without per-pixel conversion.
 * Build values with cyd_lcd_rgb565(), or pre-swap palettes once.
 */
typedef uint16_t cyd_lcd_pixel_t;

static inline cyd_lcd_pixel_t cyd_lcd_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t v = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    return (cyd_lcd_pixel_t)((v >> 8) | (v << 8));
}

/* Initialises the panel and backlight, and clears the screen to black. */
esp_err_t cyd_lcd_init(void);

void cyd_lcd_set_brightness(uint8_t brightness);

/*
 * Allocates a pixel buffer that DMA can read (internal RAM).
 * Free it with cyd_lcd_free_buffer().
 */
cyd_lcd_pixel_t *cyd_lcd_alloc_buffer(size_t pixel_count);
void cyd_lcd_free_buffer(cyd_lcd_pixel_t *buffer);

/*
 * Frame transfer. Call cyd_lcd_begin() once, any number of cyd_lcd_push(),
 * then cyd_lcd_end().
 *
 * cyd_lcd_push() waits for the previous push to finish, starts sending this
 * one and returns. With DMA the transfer is still running on return: the
 * buffer must not be written until the next cyd_lcd_push(), cyd_lcd_wait()
 * or cyd_lcd_end() has returned. That is what makes two-buffer ping-pong
 * work: compose into A, push A, compose into B, push B (waits for A), ...
 */
void cyd_lcd_begin(void);
void cyd_lcd_push(int x, int y, int w, int h, const cyd_lcd_pixel_t *pixels);
void cyd_lcd_wait(void);
void cyd_lcd_end(void);

uint32_t cyd_lcd_write_hz(void);
bool cyd_lcd_dma_enabled(void);

/*
 * Debug only: clears the screen and prints lines with the LovyanGFX built-in
 * font. Must not be called between cyd_lcd_begin() and cyd_lcd_end().
 */
void cyd_lcd_debug_print_lines(const char *const *lines, size_t count);

#ifdef __cplusplus
}
#endif
