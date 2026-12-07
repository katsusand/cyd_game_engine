/*
 * M0 benchmark: how fast can the CYD compose and send 320x240 frames in
 * 320x16 strips?
 *
 * Four measurements, each over BENCH_FRAMES frames:
 *   push     send ready-made strips only (raw bus speed)
 *   compose  compose strips only, send nothing (CPU cost of a sample scene)
 *   serial   compose a strip, send it, wait, repeat (no overlap)
 *   pingpong compose strip N+1 while strip N is being sent (two buffers)
 *
 * The sample scene is one 8bpp scrolling background layer plus 24 moving
 * 16x16 8bpp sprites with transparency, which is roughly the per-pixel work
 * the engine will do (palette lookup per layer).
 *
 * Results go to the serial log and to the screen. Press BOOT to start a
 * scrolling demo that keeps logging fps; press BOOT again to rerun.
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "cyd_lcd.h"

#define STRIP_H 16
#define STRIP_COUNT (CYD_LCD_HEIGHT / STRIP_H)
#define BENCH_FRAMES 60
#define TEX_SIZE 64
#define SPRITE_SIZE 16
#define SPRITE_COUNT 24
#define BOOT_GPIO GPIO_NUM_0

static const char *TAG = "m0_bench";

typedef struct {
    int x;
    int y;
    int dx;
    int dy;
} sprite_t;

static DRAM_ATTR uint8_t s_bg_tex[TEX_SIZE * TEX_SIZE];
static DRAM_ATTR uint8_t s_sprite_tex[SPRITE_SIZE * SPRITE_SIZE];
static DRAM_ATTR cyd_lcd_pixel_t s_palette[256];
static sprite_t s_sprites[SPRITE_COUNT];
static cyd_lcd_pixel_t *s_strip[2];

typedef struct {
    const char *name;
    int64_t us_per_frame;
} bench_result_t;

static void init_scene(void)
{
    for (int i = 0; i < 256; ++i) {
        s_palette[i] = cyd_lcd_rgb565((uint8_t)(i * 7), (uint8_t)(i * 3), (uint8_t)(255 - i));
    }
    for (int y = 0; y < TEX_SIZE; ++y) {
        for (int x = 0; x < TEX_SIZE; ++x) {
            uint8_t checker = (((x >> 3) ^ (y >> 3)) & 1) ? 40 : 0;
            s_bg_tex[y * TEX_SIZE + x] = (uint8_t)(checker + ((x + y) & 31) + 16);
        }
    }
    for (int y = 0; y < SPRITE_SIZE; ++y) {
        for (int x = 0; x < SPRITE_SIZE; ++x) {
            int cx = x * 2 - (SPRITE_SIZE - 1);
            int cy = y * 2 - (SPRITE_SIZE - 1);
            bool inside = (cx * cx + cy * cy) <= (SPRITE_SIZE - 1) * (SPRITE_SIZE - 1);
            /* index 0 is transparent */
            s_sprite_tex[y * SPRITE_SIZE + x] = inside ? (uint8_t)(200 + (y & 7)) : 0;
        }
    }
    for (int i = 0; i < SPRITE_COUNT; ++i) {
        s_sprites[i] = (sprite_t){
            .x = (i * 53) % (CYD_LCD_WIDTH - SPRITE_SIZE),
            .y = (i * 37) % (CYD_LCD_HEIGHT - SPRITE_SIZE),
            .dx = (i % 3) + 1,
            .dy = ((i % 2) ? 1 : -1) * ((i % 4) + 1),
        };
    }
}

static void move_sprites(void)
{
    for (int i = 0; i < SPRITE_COUNT; ++i) {
        sprite_t *s = &s_sprites[i];
        s->x += s->dx;
        s->y += s->dy;
        if (s->x < 0 || s->x > CYD_LCD_WIDTH - SPRITE_SIZE) {
            s->dx = -s->dx;
            s->x += s->dx * 2;
        }
        if (s->y < 0 || s->y > CYD_LCD_HEIGHT - SPRITE_SIZE) {
            s->dy = -s->dy;
            s->y += s->dy * 2;
        }
    }
}

static IRAM_ATTR void compose_strip(cyd_lcd_pixel_t *out, int strip_y, int scroll_x, int scroll_y)
{
    for (int row = 0; row < STRIP_H; ++row) {
        const uint8_t *tex_row = &s_bg_tex[((strip_y + row + scroll_y) & (TEX_SIZE - 1)) * TEX_SIZE];
        cyd_lcd_pixel_t *dst = out + row * CYD_LCD_WIDTH;
        for (int x = 0; x < CYD_LCD_WIDTH; ++x) {
            dst[x] = s_palette[tex_row[(x + scroll_x) & (TEX_SIZE - 1)]];
        }
    }

    for (int i = 0; i < SPRITE_COUNT; ++i) {
        const sprite_t *s = &s_sprites[i];
        int top = s->y > strip_y ? s->y : strip_y;
        int bottom = (s->y + SPRITE_SIZE) < (strip_y + STRIP_H) ? (s->y + SPRITE_SIZE) : (strip_y + STRIP_H);
        for (int y = top; y < bottom; ++y) {
            const uint8_t *src = &s_sprite_tex[(y - s->y) * SPRITE_SIZE];
            cyd_lcd_pixel_t *dst = out + (y - strip_y) * CYD_LCD_WIDTH + s->x;
            for (int x = 0; x < SPRITE_SIZE; ++x) {
                uint8_t idx = src[x];
                if (idx != 0) {
                    dst[x] = s_palette[idx];
                }
            }
        }
    }
}

static void frame_push_only(int frame)
{
    (void)frame;
    cyd_lcd_begin();
    for (int i = 0; i < STRIP_COUNT; ++i) {
        cyd_lcd_push(0, i * STRIP_H, CYD_LCD_WIDTH, STRIP_H, s_strip[i & 1]);
    }
    cyd_lcd_end();
}

static void frame_compose_only(int frame)
{
    for (int i = 0; i < STRIP_COUNT; ++i) {
        compose_strip(s_strip[0], i * STRIP_H, frame * 2, frame);
    }
    move_sprites();
}

static void frame_serial(int frame)
{
    cyd_lcd_begin();
    for (int i = 0; i < STRIP_COUNT; ++i) {
        compose_strip(s_strip[0], i * STRIP_H, frame * 2, frame);
        cyd_lcd_push(0, i * STRIP_H, CYD_LCD_WIDTH, STRIP_H, s_strip[0]);
        cyd_lcd_wait();
    }
    cyd_lcd_end();
    move_sprites();
}

static void frame_pingpong(int frame)
{
    cyd_lcd_begin();
    for (int i = 0; i < STRIP_COUNT; ++i) {
        /* s_strip[i & 1] was last pushed two strips ago; the push of the
           strip in between waited for it, so it is free to write. */
        cyd_lcd_pixel_t *buf = s_strip[i & 1];
        compose_strip(buf, i * STRIP_H, frame * 2, frame);
        cyd_lcd_push(0, i * STRIP_H, CYD_LCD_WIDTH, STRIP_H, buf);
    }
    cyd_lcd_end();
    move_sprites();
}

static int64_t run_bench(void (*frame_fn)(int))
{
    int64_t start = esp_timer_get_time();
    for (int f = 0; f < BENCH_FRAMES; ++f) {
        frame_fn(f);
    }
    return (esp_timer_get_time() - start) / BENCH_FRAMES;
}

static bool boot_pressed(void)
{
    return gpio_get_level(BOOT_GPIO) == 0;
}

static void wait_boot_click(void)
{
    while (!boot_pressed()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    while (boot_pressed()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void format_result(char *line, size_t len, const bench_result_t *r)
{
    snprintf(line, len, "%-8s %6.2f ms  %5.1f fps", r->name, (double)r->us_per_frame / 1000.0,
             r->us_per_frame > 0 ? 1000000.0 / (double)r->us_per_frame : 0.0);
}

static void run_all_and_report(void)
{
    /* Fill both strips once so the push-only run sends a visible pattern. */
    compose_strip(s_strip[0], 0, 0, 0);
    compose_strip(s_strip[1], STRIP_H, 0, 0);

    bench_result_t results[] = {
        { "push", run_bench(frame_push_only) },
        { "compose", run_bench(frame_compose_only) },
        { "serial", run_bench(frame_serial) },
        { "pingpong", run_bench(frame_pingpong) },
    };

    char header[3][48];
    snprintf(header[0], sizeof(header[0]), "M0 strip bench  CPU %d MHz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    snprintf(header[1], sizeof(header[1]), "SPI %" PRIu32 " MHz  DMA %s  strip 320x%d",
             cyd_lcd_write_hz() / 1000000u, cyd_lcd_dma_enabled() ? "on" : "off", STRIP_H);
    snprintf(header[2], sizeof(header[2]), "heap %u KB  DMA largest %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) / 1024));

    char lines[4][48];
    for (size_t i = 0; i < 4; ++i) {
        format_result(lines[i], sizeof(lines[i]), &results[i]);
    }

    const char *screen[] = {
        header[0], header[1], header[2], "",
        lines[0], lines[1], lines[2], lines[3], "",
        "BOOT: scrolling demo",
    };
    for (size_t i = 0; i < 3; ++i) {
        ESP_LOGI(TAG, "%s", header[i]);
    }
    for (size_t i = 0; i < 4; ++i) {
        ESP_LOGI(TAG, "%s", lines[i]);
    }
    cyd_lcd_debug_print_lines(screen, sizeof(screen) / sizeof(screen[0]));
}

static void run_demo_until_boot(void)
{
    int frame = 0;
    int frames_in_window = 0;
    int64_t window_start = esp_timer_get_time();
    while (!boot_pressed()) {
        frame_pingpong(frame++);
        ++frames_in_window;
        int64_t now = esp_timer_get_time();
        if (now - window_start >= 2000000) {
            ESP_LOGI(TAG, "demo %.1f fps", (double)frames_in_window * 1000000.0 / (double)(now - window_start));
            frames_in_window = 0;
            window_start = now;
        }
    }
    while (boot_pressed()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void bench_task(void *arg)
{
    (void)arg;
    ESP_ERROR_CHECK(cyd_lcd_init());

    s_strip[0] = cyd_lcd_alloc_buffer(CYD_LCD_WIDTH * STRIP_H);
    s_strip[1] = cyd_lcd_alloc_buffer(CYD_LCD_WIDTH * STRIP_H);
    if (s_strip[0] == NULL || s_strip[1] == NULL) {
        ESP_LOGE(TAG, "strip buffer allocation failed");
        vTaskDelete(NULL);
        return;
    }
    init_scene();

    for (;;) {
        run_all_and_report();
        wait_boot_click();
        run_demo_until_boot();
    }
}

void app_main(void)
{
    const gpio_config_t boot = {
        .pin_bit_mask = 1ULL << BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&boot));

    /* The game task owns the LCD and runs on core 1 (docs/design.md). */
    xTaskCreatePinnedToCore(bench_task, "game", 8192, NULL, 5, NULL, 1);
}
