#include "cyd_lcd.h"

#include "driver/spi_common.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sdkconfig.h"
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

/*
 * LGFX_CYD is copied from esp32_project
 * (components/platform/cyd_display/cyd_display.cpp, e8bb9a5).
 * Changes: Kconfig prefix CYD_LCD_, configurable write clock, SPI DMA.
 */

namespace {

const char *TAG = "cyd_lcd";

#ifdef CONFIG_CYD_LCD_RGB_ORDER
constexpr bool LCD_RGB_ORDER = true;
#else
constexpr bool LCD_RGB_ORDER = false;
#endif

#ifdef CONFIG_CYD_LCD_INVERT
constexpr bool LCD_INVERT = true;
#else
constexpr bool LCD_INVERT = false;
#endif

#ifdef CONFIG_CYD_LCD_READABLE
constexpr bool LCD_READABLE = true;
#else
constexpr bool LCD_READABLE = false;
#endif

#ifdef CONFIG_CYD_LCD_USE_DMA
constexpr bool LCD_USE_DMA = true;
#else
constexpr bool LCD_USE_DMA = false;
#endif

constexpr uint32_t LCD_WRITE_HZ = (uint32_t)CONFIG_CYD_LCD_SPI_WRITE_HZ;

spi_host_device_t spi_host_from_config(int host)
{
    return (host == 3) ? SPI3_HOST : SPI2_HOST;
}

class LGFX_CYD : public lgfx::LGFX_Device
{
#if CONFIG_CYD_LCD_PANEL_ILI9341
    lgfx::Panel_ILI9341 _panel_instance;
#elif CONFIG_CYD_LCD_PANEL_ILI9341_2
    lgfx::Panel_ILI9341_2 _panel_instance;
#elif CONFIG_CYD_LCD_PANEL_ST7789
    lgfx::Panel_ST7789 _panel_instance;
#else
#error "Unsupported CYD LCD panel type"
#endif
    lgfx::Bus_SPI _bus_instance;
    lgfx::Light_PWM _light_instance;

public:
    LGFX_CYD(void)
    {
        {
            auto cfg = _bus_instance.config();
            cfg.spi_host = spi_host_from_config(CONFIG_CYD_LCD_SPI_HOST);
            cfg.spi_mode = 0;
            cfg.freq_write = LCD_WRITE_HZ;
            cfg.freq_read = 16000000;
            cfg.spi_3wire = false;
            cfg.use_lock = true;
            cfg.dma_channel = LCD_USE_DMA ? SPI_DMA_CH_AUTO : SPI_DMA_DISABLED;
            cfg.pin_sclk = CONFIG_CYD_LCD_PIN_SCLK;
            cfg.pin_mosi = CONFIG_CYD_LCD_PIN_MOSI;
            cfg.pin_miso = CONFIG_CYD_LCD_PIN_MISO;
            cfg.pin_dc = CONFIG_CYD_LCD_PIN_DC;
            _bus_instance.config(cfg);
            _panel_instance.setBus(&_bus_instance);
        }

        {
            auto cfg = _panel_instance.config();
            cfg.pin_cs = CONFIG_CYD_LCD_PIN_CS;
            cfg.pin_rst = CONFIG_CYD_LCD_PIN_RST;
            cfg.pin_busy = -1;
            cfg.panel_width = 240;
            cfg.panel_height = 320;
            cfg.offset_x = CONFIG_CYD_LCD_OFFSET_X;
            cfg.offset_y = CONFIG_CYD_LCD_OFFSET_Y;
            cfg.offset_rotation = CONFIG_CYD_LCD_OFFSET_ROTATION;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits = 1;
            cfg.readable = LCD_READABLE;
            cfg.invert = LCD_INVERT;
            cfg.rgb_order = LCD_RGB_ORDER;
            cfg.dlen_16bit = false;
            cfg.bus_shared = false;
            _panel_instance.config(cfg);
        }

        {
            auto cfg = _light_instance.config();
            cfg.pin_bl = CONFIG_CYD_LCD_BACKLIGHT_GPIO;
            cfg.invert = false;
            cfg.freq = 44100;
            cfg.pwm_channel = 7;
            _light_instance.config(cfg);
            _panel_instance.setLight(&_light_instance);
        }

        setPanel(&_panel_instance);
    }
};

LGFX_CYD s_lcd;
bool s_initialized = false;

} // namespace

extern "C" esp_err_t cyd_lcd_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(s_lcd.init(), ESP_FAIL, TAG, "panel init failed");
    s_lcd.setRotation(CONFIG_CYD_LCD_ROTATION);
    ESP_RETURN_ON_FALSE(s_lcd.width() == CYD_LCD_WIDTH && s_lcd.height() == CYD_LCD_HEIGHT,
                        ESP_ERR_INVALID_STATE, TAG, "rotation %d gives %dx%d, need %dx%d",
                        CONFIG_CYD_LCD_ROTATION, (int)s_lcd.width(), (int)s_lcd.height(),
                        CYD_LCD_WIDTH, CYD_LCD_HEIGHT);
    s_lcd.fillScreen(TFT_BLACK);
    s_lcd.setBrightness(CONFIG_CYD_LCD_BACKLIGHT_BRIGHTNESS);
    s_initialized = true;
    ESP_LOGI(TAG, "ready: %dx%d, write %u.%u MHz, DMA %s", CYD_LCD_WIDTH, CYD_LCD_HEIGHT,
             (unsigned)(LCD_WRITE_HZ / 1000000u), (unsigned)(LCD_WRITE_HZ % 1000000u / 100000u),
             LCD_USE_DMA ? "on" : "off");
    return ESP_OK;
}

extern "C" void cyd_lcd_set_brightness(uint8_t brightness)
{
    s_lcd.setBrightness(brightness);
}

extern "C" cyd_lcd_pixel_t *cyd_lcd_alloc_buffer(size_t pixel_count)
{
    return static_cast<cyd_lcd_pixel_t *>(
        heap_caps_malloc(pixel_count * sizeof(cyd_lcd_pixel_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
}

extern "C" void cyd_lcd_free_buffer(cyd_lcd_pixel_t *buffer)
{
    heap_caps_free(buffer);
}

extern "C" void cyd_lcd_begin(void)
{
    s_lcd.startWrite();
}

extern "C" void cyd_lcd_push(int x, int y, int w, int h, const cyd_lcd_pixel_t *pixels)
{
    /* swap565_t is LovyanGFX's name for byte-swapped RGB565, so it is sent
       as is. pushImageDMA falls back to a blocking write without DMA. */
    s_lcd.pushImageDMA(x, y, w, h, reinterpret_cast<const lgfx::swap565_t *>(pixels));
}

extern "C" void cyd_lcd_wait(void)
{
    s_lcd.waitDMA();
}

extern "C" void cyd_lcd_end(void)
{
    s_lcd.waitDMA();
    s_lcd.endWrite();
}

extern "C" uint32_t cyd_lcd_write_hz(void)
{
    return LCD_WRITE_HZ;
}

extern "C" bool cyd_lcd_dma_enabled(void)
{
    return LCD_USE_DMA;
}

extern "C" void cyd_lcd_debug_print_lines(const char *const *lines, size_t count)
{
    s_lcd.fillScreen(TFT_BLACK);
    s_lcd.setTextColor(TFT_WHITE, TFT_BLACK);
    s_lcd.setFont(&fonts::Font2);
    s_lcd.setTextSize(1);
    int y = 4;
    for (size_t i = 0; i < count; ++i) {
        s_lcd.drawString(lines[i] ? lines[i] : "", 4, y);
        y += 16;
    }
}
