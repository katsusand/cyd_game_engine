#include "ge_port_cyd.h"

#include <string.h>

#include "cyd_buttons_i2c.h"
#include "cyd_lcd.h"
#include "cyd_pad_uart.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "touch_calibration_logic.h"
#include "xpt2046_softspi.h"

#define BOOT_GPIO GPIO_NUM_0

/*
 * Boot window: right after the LCD is up, a hint is shown and BOOT is polled.
 * Holding BOOT for GE_PORT_CAL_HOLD_MS inside GE_PORT_CAL_WINDOW_MS requests the
 * touch calibration. BOOT must be pressed after reset: low at reset is download mode.
 */
#define GE_PORT_CAL_WINDOW_MS 1000
#define GE_PORT_CAL_HOLD_MS 200
#define GE_PORT_CAL_POLL_MS 10
#define GE_PORT_CAL_RELEASE_MAX_MS 5000

/* Touch calibration in NVS: one blob of uint16_t[8], the layout of esp32_project's touch_cal. */
#define NVS_NAMESPACE "ge_input"
#define NVS_KEY_TOUCH_CAL "touch_cal"

#ifndef CONFIG_CYD_LCD_OFFSET_ROTATION
#define CONFIG_CYD_LCD_OFFSET_ROTATION 0
#endif
#ifndef CONFIG_CYD_TOUCH_OFFSET_ROTATION
#define CONFIG_CYD_TOUCH_OFFSET_ROTATION 0
#endif
#ifndef CONFIG_CYD_TOUCH_X_MIN
#define CONFIG_CYD_TOUCH_X_MIN 300
#define CONFIG_CYD_TOUCH_X_MAX 3900
#define CONFIG_CYD_TOUCH_Y_MIN 400
#define CONFIG_CYD_TOUCH_Y_MAX 3900
#endif

static const char *TAG = "ge_port_cyd";

static ge_touch_geom_t s_geom;
static ge_touch_map_t s_map;
static bool s_touch_ready;     /* xpt2046_softspi_init() succeeded */
static bool s_cal_needed;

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
    out->held = ((gpio_get_level(BOOT_GPIO) == 0) ? GE_BTN_START : 0) | cyd_buttons_i2c_read() |
                cyd_pad_uart_read();
    out->touching = false;
    out->touch_x = 0;
    out->touch_y = 0;
    out->touch_raw_x = 0;
    out->touch_raw_y = 0;
    if (!s_touch_ready) {
        return;
    }
    int16_t rx = 0;
    int16_t ry = 0;
    bool touched = false;
    if (xpt2046_softspi_get_raw(&rx, &ry, &touched) != ESP_OK || !touched) {
        return;
    }
    int32_t x, y;
    ge_touch_map_raw(&s_map, rx, ry, &x, &y);
    out->touching = true;
    out->touch_raw_x = rx;
    out->touch_raw_y = ry;
    out->touch_x = (int16_t)(x < 0 ? 0 : (x >= GE_SCREEN_W ? GE_SCREEN_W - 1 : x));
    out->touch_y = (int16_t)(y < 0 ? 0 : (y >= GE_SCREEN_H ? GE_SCREEN_H - 1 : y));
}

/* Shows the hint and watches BOOT. True when calibration was requested. */
static bool boot_window_wants_calibration(void)
{
    static const char *const lines[] = { "Hold BOOT: touch calibration" };
    cyd_lcd_debug_print_lines(lines, 1);
    bool requested = false;
    int held_ms = 0;
    for (int t = 0; t < GE_PORT_CAL_WINDOW_MS && !requested; t += GE_PORT_CAL_POLL_MS) {
        vTaskDelay(pdMS_TO_TICKS(GE_PORT_CAL_POLL_MS));
        held_ms = (gpio_get_level(BOOT_GPIO) == 0) ? held_ms + GE_PORT_CAL_POLL_MS : 0;
        requested = held_ms >= GE_PORT_CAL_HOLD_MS;
    }
    if (requested) {
        /* Do not let the still-held button count as a START press in the first scene. */
        for (int t = 0; t < GE_PORT_CAL_RELEASE_MAX_MS && gpio_get_level(BOOT_GPIO) == 0;
             t += GE_PORT_CAL_POLL_MS) {
            vTaskDelay(pdMS_TO_TICKS(GE_PORT_CAL_POLL_MS));
        }
    }
    cyd_lcd_debug_print_lines(NULL, 0);   /* black screen; the first frame redraws every strip anyway */
    return requested;
}

/* Loads the saved calibration into s_map. False when absent or unusable. */
static bool load_saved_calibration(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint16_t params[TOUCH_CAL_PARAM_COUNT];
    size_t size = sizeof(params);
    esp_err_t err = nvs_get_blob(h, NVS_KEY_TOUCH_CAL, params, &size);
    nvs_close(h);
    if (err != ESP_OK) {
        return false;
    }
    if (size != sizeof(params) || !touch_cal_params_valid(params)) {
        ESP_LOGW(TAG, "saved touch calibration rejected (size %u)", (unsigned)size);
        return false;
    }
    ge_touch_map_t map;
    if (!ge_touch_map_init(&map, &s_geom, params)) {
        ESP_LOGW(TAG, "saved touch calibration does not solve");
        return false;
    }
    s_map = map;
    return true;
}

static void touch_init(void)
{
    s_geom = (ge_touch_geom_t){
        .width = GE_SCREEN_W,
        .height = GE_SCREEN_H,
        .lcd_rotation = CONFIG_CYD_LCD_ROTATION,
        .lcd_offset_rotation = CONFIG_CYD_LCD_OFFSET_ROTATION,
        .touch_offset_rotation = CONFIG_CYD_TOUCH_OFFSET_ROTATION,
        .x_min = CONFIG_CYD_TOUCH_X_MIN,
        .x_max = CONFIG_CYD_TOUCH_X_MAX,
        .y_min = CONFIG_CYD_TOUCH_Y_MIN,
        .y_max = CONFIG_CYD_TOUCH_Y_MAX,
    };
    bool saved = load_saved_calibration();
    if (!saved && !ge_touch_map_init_default(&s_map, &s_geom)) {
        ESP_LOGE(TAG, "default touch map does not solve; check CYD_TOUCH_* range");
    }
    ESP_LOGI(TAG, "touch calibration: %s", saved ? "saved (NVS ge_input/touch_cal)" : "default range");
    s_cal_needed = !saved;

#if CONFIG_CYD_TOUCH_ENABLED
    if (xpt2046_softspi_init() != ESP_OK) {
        ESP_LOGW(TAG, "touch init failed; running without touch");
        return;
    }
    s_touch_ready = true;
    /* One read, timed once: the per-tick cost of the soft SPI on this board. */
    int16_t rx, ry;
    bool touched;
    int64_t t0 = esp_timer_get_time();
    esp_err_t err = xpt2046_softspi_get_raw(&rx, &ry, &touched);
    int64_t dt = esp_timer_get_time() - t0;
    ESP_LOGI(TAG, "touch read takes %lld us (%s, touched=%d)", (long long)dt, esp_err_to_name(err), touched);
#else
    ESP_LOGI(TAG, "touch disabled in Kconfig");
#endif
}

const ge_touch_geom_t *ge_port_cyd_touch_geom(void)
{
    return &s_geom;
}

bool ge_port_cyd_touch_cal_needed(void)
{
    return s_touch_ready && s_cal_needed;
}

void ge_port_cyd_touch_cal_save(void *ctx, const uint16_t params[TOUCH_CAL_PARAM_COUNT])
{
    (void)ctx;
    ge_touch_map_t map;
    if (!ge_touch_map_init(&map, &s_geom, params)) {
        ESP_LOGE(TAG, "touch calibration does not solve; not saved");
        return;
    }
    s_map = map;   /* applies now even if the write below fails */
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, NVS_KEY_TOUCH_CAL, params, sizeof(uint16_t) * TOUCH_CAL_PARAM_COUNT);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving touch calibration failed: %s (applied until reboot)", esp_err_to_name(err));
        return;
    }
    s_cal_needed = false;
    ESP_LOGI(TAG, "touch calibration saved");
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
    ESP_RETURN_ON_ERROR(cyd_buttons_i2c_init(), TAG, "i2c buttons");
    ESP_RETURN_ON_ERROR(cyd_pad_uart_init(), TAG, "uart pad");
    touch_init();
    if (s_touch_ready && boot_window_wants_calibration()) {
        ESP_LOGI(TAG, "BOOT held in the boot window: touch calibration requested");
        s_cal_needed = true;
    }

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
