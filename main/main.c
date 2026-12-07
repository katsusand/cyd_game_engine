/*
 * Picks what the firmware runs (menuconfig: "Game app"):
 *   M1 demo           ge_core + ge_gfx with the CYD port (default)
 *   M0 strip bench    LCD transfer benchmark, docs/m0_benchmark.md
 * Either runs in the game task on core 1 (docs/design.md, Game Loop).
 */

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#if CONFIG_APP_M0_STRIP_BENCH
#include "m0_strip_bench.h"
#else
#include "ge_port_cyd.h"
#include "m1_demo.h"
#endif

static const char *TAG = "main";

#if !CONFIG_APP_M0_STRIP_BENCH
static ge_engine_t s_engine;
static ge_platform_t s_platform;
#endif

static void game_task(void *arg)
{
    (void)arg;
#if CONFIG_APP_M0_STRIP_BENCH
    m0_strip_bench_run();
#else
    ge_pixel_t *strip_a = NULL;
    ge_pixel_t *strip_b = NULL;
    ESP_ERROR_CHECK(ge_port_cyd_init(&s_platform, &strip_a, &strip_b));
    ge_engine_init(&s_engine, &s_platform, strip_a, strip_b, CONFIG_APP_TICK_HZ);
    m1_demo_start(&s_engine);
    ESP_LOGI(TAG, "M1 demo running at %d ticks/s", CONFIG_APP_TICK_HZ);
    uint32_t last_log_ticks = 0;
    for (;;) {
        ge_engine_step(&s_engine);
        if (s_engine.stats.ticks - last_log_ticks >= (uint32_t)CONFIG_APP_TICK_HZ * 5) {
            ge_stats_t *st = &s_engine.stats;
            last_log_ticks = st->ticks;
            ESP_LOGI(TAG, "fps %u.%u, render %u us, strips %u, dropped ticks %u",
                     st->fps_x10 / 10, st->fps_x10 % 10, (unsigned)st->last_render_us,
                     (unsigned)st->strips_sent, (unsigned)st->dropped_ticks);
            /* Per strip: avg and max of the last frame, peak over this log window. */
            ESP_LOGI(TAG, "compose %u us / %u strips, per strip avg %u max %u peak %u us",
                     (unsigned)st->last_compose_us, (unsigned)st->last_strips,
                     st->last_strips ? (unsigned)(st->last_compose_us / st->last_strips) : 0u,
                     (unsigned)st->last_compose_strip_max_us, (unsigned)st->compose_strip_peak_us);
            st->compose_strip_peak_us = 0;
        }
    }
#endif
    ESP_LOGE(TAG, "game task ended");
    vTaskDelete(NULL);
}

void app_main(void)
{
    xTaskCreatePinnedToCore(game_task, "game", 8192, NULL, 5, NULL, 1);
}
