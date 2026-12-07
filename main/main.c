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
            last_log_ticks = s_engine.stats.ticks;
            ESP_LOGI(TAG, "fps %u.%u, render %u us, strips %u, dropped ticks %u",
                     s_engine.stats.fps_x10 / 10, s_engine.stats.fps_x10 % 10,
                     (unsigned)s_engine.stats.last_render_us, (unsigned)s_engine.stats.strips_sent,
                     (unsigned)s_engine.stats.dropped_ticks);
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
