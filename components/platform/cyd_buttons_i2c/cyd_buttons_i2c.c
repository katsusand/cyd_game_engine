#include "cyd_buttons_i2c.h"

#include "cyd_buttons_i2c_logic.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if !defined(CONFIG_CYD_BUTTONS_I2C_OFF)

#include "driver/i2c_master.h"

#if defined(CONFIG_CYD_BUTTONS_I2C_PCF8574)
#define CHIP CYD_BUTTONS_I2C_CHIP_PCF8574
#elif defined(CONFIG_CYD_BUTTONS_I2C_TCA9555)
#define CHIP CYD_BUTTONS_I2C_CHIP_TCA9555
#elif defined(CONFIG_CYD_BUTTONS_I2C_MCP23017)
#define CHIP CYD_BUTTONS_I2C_CHIP_MCP23017
#else
#error "no CYD I2C buttons chip selected"
#endif

#define XFER_TIMEOUT_MS 5
#define PROBE_TIMEOUT_MS 50
#define ERROR_LOG_EVERY 100

static const char *TAG = "cyd_buttons_i2c";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static const cyd_buttons_i2c_desc_t *s_desc;
static bool s_active;
static uint32_t s_errors;

esp_err_t cyd_buttons_i2c_init(void)
{
    if (s_active) {
        return ESP_OK;
    }
    s_desc = cyd_buttons_i2c_desc(CHIP);

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = CONFIG_CYD_BUTTONS_I2C_PORT,
        .sda_io_num = CONFIG_CYD_BUTTONS_I2C_SDA_GPIO,
        .scl_io_num = CONFIG_CYD_BUTTONS_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, /* fallback only; use external 4.7k */
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2c_new_master_bus failed: %s; buttons disabled", esp_err_to_name(err));
        s_bus = NULL;
        return ESP_OK;
    }

    err = i2c_master_probe(s_bus, CONFIG_CYD_BUTTONS_I2C_ADDR, PROBE_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no device at 0x%02x (%s); buttons disabled", CONFIG_CYD_BUTTONS_I2C_ADDR,
                 esp_err_to_name(err));
        goto fail;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CONFIG_CYD_BUTTONS_I2C_ADDR,
        .scl_speed_hz = CONFIG_CYD_BUTTONS_I2C_CLOCK_HZ,
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "add_device failed: %s; buttons disabled", esp_err_to_name(err));
        goto fail;
    }

    for (size_t i = 0; i < s_desc->init_count; i++) {
        const cyd_buttons_i2c_write_t *w = &s_desc->init[i];
        uint8_t buf[2];
        size_t n = 0;
        if (w->has_reg) {
            buf[n++] = w->reg;
        }
        buf[n++] = w->value;
        err = i2c_master_transmit(s_dev, buf, n, XFER_TIMEOUT_MS);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "init write %u failed: %s; buttons disabled", (unsigned)i,
                     esp_err_to_name(err));
            i2c_master_bus_rm_device(s_dev);
            s_dev = NULL;
            goto fail;
        }
    }

    s_active = true;
    ESP_LOGI(TAG, "ready: addr 0x%02x, %d Hz, SDA %d SCL %d", CONFIG_CYD_BUTTONS_I2C_ADDR,
             CONFIG_CYD_BUTTONS_I2C_CLOCK_HZ, CONFIG_CYD_BUTTONS_I2C_SDA_GPIO,
             CONFIG_CYD_BUTTONS_I2C_SCL_GPIO);
    return ESP_OK;

fail:
    i2c_del_master_bus(s_bus);
    s_bus = NULL;
    return ESP_OK;
}

uint32_t cyd_buttons_i2c_read(void)
{
    if (!s_active) {
        return 0;
    }
    uint8_t rx[CYD_BUTTONS_I2C_MAX_READ] = { 0xFF, 0xFF };
    esp_err_t err;
    if (s_desc->read_has_reg) {
        err = i2c_master_transmit_receive(s_dev, &s_desc->read_reg, 1, rx, s_desc->read_len,
                                          XFER_TIMEOUT_MS);
    } else {
        err = i2c_master_receive(s_dev, rx, s_desc->read_len, XFER_TIMEOUT_MS);
    }
    if (err != ESP_OK) {
        if (s_errors == 0 || (s_errors + 1) % ERROR_LOG_EVERY == 0) {
            ESP_LOGW(TAG, "read failed: %s (errors so far: %u)", esp_err_to_name(err),
                     (unsigned)(s_errors + 1));
        }
        s_errors++;
        return 0;
    }
    return cyd_buttons_i2c_decode(CHIP, rx);
}

bool cyd_buttons_i2c_active(void)
{
    return s_active;
}

uint32_t cyd_buttons_i2c_error_count(void)
{
    return s_errors;
}

#else /* Off */

esp_err_t cyd_buttons_i2c_init(void) { return ESP_OK; }
uint32_t cyd_buttons_i2c_read(void) { return 0; }
bool cyd_buttons_i2c_active(void) { return false; }
uint32_t cyd_buttons_i2c_error_count(void) { return 0; }

#endif
