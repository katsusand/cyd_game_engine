#include "ge_port_cyd.h"

#include "cyd_lcd.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BOOT_GPIO GPIO_NUM_0

static const char *TAG = "ge_port_cyd";

_Static_assert(sizeof(ge_pixel_t) == sizeof(cyd_lcd_pixel_t), "same pixel format");
_Static_assert(GE_SCREEN_W == CYD_LCD_WIDTH && GE_SCREEN_H == CYD_LCD_HEIGHT, "same screen size");

static int64_t port_now_us(void *ctx)
{
    (void)ctx;
    return esp_timer_get_time();
}

static void port_idle_us(void *ctx, int64_t us)
{
    (void)ctx;
    /* Sleep whole ticks (1 ms at CONFIG_FREERTOS_HZ=1000); yield for less. */
    TickType_t ticks = (TickType_t)(us / (1000000 / configTICK_RATE_HZ));
    if (ticks > 0) {
        vTaskDelay(ticks);
    } else {
        taskYIELD();
    }
}

static void port_read_input(void *ctx, ge_raw_input_t *out)
{
    (void)ctx;
    out->held = (gpio_get_level(BOOT_GPIO) == 0) ? GE_BTN_START : 0;
    out->touching = false;
}

static void port_frame_begin(void *ctx)
{
    (void)ctx;
    cyd_lcd_begin();
}

static void port_push_strip(void *ctx, int y, const ge_pixel_t *pixels)
{
    (void)ctx;
    cyd_lcd_push(0, y, GE_SCREEN_W, GE_STRIP_H, pixels);
}

static void port_frame_end(void *ctx)
{
    (void)ctx;
    cyd_lcd_end();
}

esp_err_t ge_port_cyd_init(ge_platform_t *platform, ge_pixel_t **strip_a, ge_pixel_t **strip_b)
{
    const gpio_config_t boot = {
        .pin_bit_mask = 1ULL << BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&boot), TAG, "BOOT gpio");
    ESP_RETURN_ON_ERROR(cyd_lcd_init(), TAG, "lcd");

    *strip_a = cyd_lcd_alloc_buffer(GE_STRIP_PIXELS);
    *strip_b = cyd_lcd_alloc_buffer(GE_STRIP_PIXELS);
    ESP_RETURN_ON_FALSE(*strip_a != NULL && *strip_b != NULL, ESP_ERR_NO_MEM, TAG, "strip buffers");

    *platform = (ge_platform_t){
        .ctx = NULL,
        .now_us = port_now_us,
        .idle_us = port_idle_us,
        .read_input = port_read_input,
        .frame_begin = port_frame_begin,
        .push_strip = port_push_strip,
        .frame_end = port_frame_end,
    };
    return ESP_OK;
}
