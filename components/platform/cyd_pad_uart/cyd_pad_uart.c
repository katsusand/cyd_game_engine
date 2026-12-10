#include "cyd_pad_uart.h"

#include "cyd_pad_uart_logic.h"
#include "esp_log.h"
#include "sdkconfig.h"

#ifdef CONFIG_CYD_PAD_UART_ENABLED

/*
 * Pin clash with the I2C buttons (same default GPIOs 27/22). Checked at build
 * time: the two drivers would fight over the pins at run time.
 */
#if !defined(CONFIG_CYD_BUTTONS_I2C_OFF)
#if CONFIG_CYD_PAD_UART_TX_GPIO == CONFIG_CYD_BUTTONS_I2C_SDA_GPIO || \
    CONFIG_CYD_PAD_UART_TX_GPIO == CONFIG_CYD_BUTTONS_I2C_SCL_GPIO || \
    CONFIG_CYD_PAD_UART_RX_GPIO == CONFIG_CYD_BUTTONS_I2C_SDA_GPIO || \
    CONFIG_CYD_PAD_UART_RX_GPIO == CONFIG_CYD_BUTTONS_I2C_SCL_GPIO
#error "CYD UART pad and CYD I2C buttons share a GPIO: set the I2C buttons chip to Off or move the pins (menuconfig)"
#endif
#endif

#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pad_proto.h"

#define PORT ((uart_port_t)CONFIG_CYD_PAD_UART_PORT)

/* Driver RX ring buffer; must be larger than the 128-byte hardware FIFO.
 * Replies are at most PAD_PROTO_MAX_PACKET (71) bytes and are read at once. */
#define RX_BUF_BYTES 256
/* RX idle time (in symbols) before the driver moves FIFO bytes to the ring
 * buffer. 2 symbols = about 0.17 ms at 115200 bps (driver default 10 = 0.87 ms). */
#define RX_TOUT_SYMBOLS 2

#define TASK_STACK 4096
/* Core 0 has only the IDF system tasks (ipc, esp_timer: higher) and idle.
 * Above the game task's 5 so a poll is never delayed by anything of ours; it
 * sleeps almost all the time (about 1.6 ms of UART wait per 4 ms period). */
#define TASK_PRIO 6
#define TASK_CORE 0

#define SWITCH_REPLY_MS 3 /* 9-byte reply arrives about 1.4 ms after the request starts */
#define SETUP_REPLY_MS 20 /* F1, ID, features */
#define RESET_GAP_MS 10   /* after the two resets */
#define IDLE_MS 20        /* sleep between retry checks while disconnected */
#define ERROR_LOG_EVERY 100

static const char *TAG = "cyd_pad_uart";

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static cyd_pad_uart_logic_t s_logic; /* guarded by s_lock */
static bool s_started;               /* written once in init, before the task runs */
static pad_proto_decoder_t s_dec;    /* input task only */

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const char *result_name(cyd_pad_uart_result_t r)
{
    switch (r) {
    case CYD_PAD_UART_RESULT_OK: return "ok";
    case CYD_PAD_UART_RESULT_TIMEOUT: return "timeout";
    case CYD_PAD_UART_RESULT_SUM: return "sum error";
    case CYD_PAD_UART_RESULT_BAD_STATUS: return "bad status";
    case CYD_PAD_UART_RESULT_MALFORMED: return "malformed";
    }
    return "?";
}

static void send_packet(uint8_t dst, const uint8_t *req, size_t req_len)
{
    uint8_t pkt[PAD_PROTO_MAX_PACKET];
    size_t n = pad_proto_encode(dst, req, req_len, pkt, sizeof(pkt));
    if (n > 0) {
        uart_write_bytes(PORT, pkt, n);
    }
}

/*
 * Sends one request and waits up to timeout_ms for a packet to the host.
 * On OK, s_dec.data / s_dec.data_len hold the reply DATA. Packets to other
 * addresses are skipped; a SUM or framing error ends the wait at once.
 */
static cyd_pad_uart_result_t exchange(uint8_t dst, const uint8_t *req, size_t req_len,
                                      uint32_t timeout_ms)
{
    uart_flush_input(PORT); /* drop late bytes of an earlier reply */
    pad_proto_decoder_reset(&s_dec);
    send_packet(dst, req, req_len);

    const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    for (;;) {
        const int64_t left_us = deadline - esp_timer_get_time();
        if (left_us <= 0) {
            return CYD_PAD_UART_RESULT_TIMEOUT;
        }
        size_t avail = 0;
        uart_get_buffered_data_len(PORT, &avail);
        uint8_t buf[32];
        const size_t want = avail == 0 ? 1 : (avail < sizeof(buf) ? avail : sizeof(buf));
        /* +1 tick: the first tick may be partial, so this never waits too short. */
        const TickType_t wait = pdMS_TO_TICKS((uint32_t)(left_us / 1000)) + 1;
        const int got = uart_read_bytes(PORT, buf, want, wait);
        for (int i = 0; i < got; i++) {
            switch (pad_proto_decoder_feed(&s_dec, buf[i])) {
            case PAD_PROTO_FEED_PACKET:
                if (s_dec.dst == PAD_PROTO_ADDR_HOST) {
                    return CYD_PAD_UART_RESULT_OK;
                }
                break;
            case PAD_PROTO_FEED_ERR_SUM:
                return CYD_PAD_UART_RESULT_SUM;
            case PAD_PROTO_FEED_ERR_OVERFLOW:
            case PAD_PROTO_FEED_ERR_FORMAT:
                return CYD_PAD_UART_RESULT_MALFORMED;
            case PAD_PROTO_FEED_NONE:
                break;
            }
        }
    }
}

/* Startup sequence: reset x2, F1 01, then ID and features for the log.
 * True when F1 was answered (ID / features failures only warn). */
static bool try_connect(void)
{
    uint8_t req[PAD_PROTO_REQ_MAX];
    size_t n = pad_proto_req_reset(req);
    uart_flush_input(PORT);
    send_packet(PAD_PROTO_ADDR_BROADCAST, req, n);
    send_packet(PAD_PROTO_ADDR_BROADCAST, req, n);
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(RESET_GAP_MS));
    vTaskDelay(pdMS_TO_TICKS(RESET_GAP_MS));

    n = pad_proto_req_set_addr(req);
    if (exchange(PAD_PROTO_ADDR_BROADCAST, req, n, SETUP_REPLY_MS) != CYD_PAD_UART_RESULT_OK ||
        !cyd_pad_uart_logic_set_addr_reply_ok(s_dec.data, s_dec.data_len)) {
        return false;
    }

    char id[PAD_PROTO_ID_MAX_LEN + 1];
    n = pad_proto_req_id(req);
    if (exchange(PAD_PROTO_ADDR_PAD, req, n, SETUP_REPLY_MS) != CYD_PAD_UART_RESULT_OK ||
        !pad_proto_parse_id_reply(s_dec.data, s_dec.data_len, id, sizeof(id))) {
        ESP_LOGW(TAG, "pad: no valid ID reply");
        strcpy(id, "?");
    }

    uint8_t players = 0;
    uint8_t buttons = 0;
    n = pad_proto_req_features(req);
    if (exchange(PAD_PROTO_ADDR_PAD, req, n, SETUP_REPLY_MS) != CYD_PAD_UART_RESULT_OK ||
        !pad_proto_parse_features_reply(s_dec.data, s_dec.data_len, &players, &buttons)) {
        ESP_LOGW(TAG, "pad: no valid features reply");
        ESP_LOGI(TAG, "pad: id \"%s\", features unknown", id);
        return true;
    }
    if (players != PAD_PROTO_PLAYERS || buttons < PAD_PROTO_BUTTONS) {
        ESP_LOGW(TAG, "pad: unexpected features; reading player 1 anyway");
    }
    ESP_LOGI(TAG, "pad: id \"%s\", %u player%s, %u buttons", id, (unsigned)players,
             players == 1 ? "" : "s", (unsigned)buttons);
    return true;
}

static void log_counters(const char *what)
{
    cyd_pad_uart_logic_t c;
    taskENTER_CRITICAL(&s_lock);
    c = s_logic;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "%s (errors so far: %u; timeout %u, sum %u, status %u, malformed %u)", what,
             (unsigned)cyd_pad_uart_logic_error_count(&c), (unsigned)c.timeouts,
             (unsigned)c.sum_errors, (unsigned)c.bad_status, (unsigned)c.malformed);
}

static void pad_task(void *arg)
{
    (void)arg;
    const TickType_t period = pdMS_TO_TICKS(CONFIG_CYD_PAD_UART_POLL_MS);
    ESP_LOGI(TAG, "polling every %d ms (%u ticks), UART%d TX %d RX %d, %d bps",
             CONFIG_CYD_PAD_UART_POLL_MS, (unsigned)period, CONFIG_CYD_PAD_UART_PORT,
             CONFIG_CYD_PAD_UART_TX_GPIO, CONFIG_CYD_PAD_UART_RX_GPIO, CONFIG_CYD_PAD_UART_BAUD);
    bool absent_logged = false;
    bool connected = false;
    TickType_t last_wake = xTaskGetTickCount();

    for (;;) {
        if (!connected) {
            const uint32_t now = now_ms();
            bool due;
            taskENTER_CRITICAL(&s_lock);
            due = cyd_pad_uart_logic_retry_due(&s_logic, now);
            if (due) {
                cyd_pad_uart_logic_retry_started(&s_logic, now);
            }
            taskEXIT_CRITICAL(&s_lock);
            if (due && try_connect()) {
                taskENTER_CRITICAL(&s_lock);
                cyd_pad_uart_logic_connected(&s_logic);
                taskEXIT_CRITICAL(&s_lock);
                connected = true;
                absent_logged = false;
                log_counters("pad connected");
                last_wake = xTaskGetTickCount(); /* no catch-up burst after the setup waits */
            } else {
                if (due && !absent_logged) {
                    ESP_LOGW(TAG, "no pad answered; running without it, retrying every %u ms",
                             (unsigned)CYD_PAD_UART_RETRY_MS);
                    absent_logged = true;
                }
                vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
            }
            continue;
        }

        uint8_t req[PAD_PROTO_REQ_MAX];
        const size_t n = pad_proto_req_switch(req);
        uint32_t buttons = 0;
        cyd_pad_uart_result_t r = exchange(PAD_PROTO_ADDR_PAD, req, n, SWITCH_REPLY_MS);
        if (r == CYD_PAD_UART_RESULT_OK) {
            r = cyd_pad_uart_logic_switch_reply(s_dec.data, s_dec.data_len, &buttons);
        }
        cyd_pad_uart_event_t ev;
        uint32_t errors;
        taskENTER_CRITICAL(&s_lock);
        ev = cyd_pad_uart_logic_poll_result(&s_logic, r, buttons);
        errors = cyd_pad_uart_logic_error_count(&s_logic);
        taskEXIT_CRITICAL(&s_lock);

        if (r != CYD_PAD_UART_RESULT_OK && (errors == 1 || errors % ERROR_LOG_EVERY == 0)) {
            ESP_LOGW(TAG, "switch read failed: %s (errors so far: %u)", result_name(r),
                     (unsigned)errors);
        }
        if (ev == CYD_PAD_UART_EVENT_DISCONNECTED) {
            connected = false;
            absent_logged = true; /* the line below already says it */
            ESP_LOGW(TAG, "pad lost after %u failed reads; buttons released, retrying every %u ms",
                     (unsigned)CYD_PAD_UART_FAIL_LIMIT, (unsigned)CYD_PAD_UART_RETRY_MS);
            log_counters("pad disconnected");
            continue;
        }
        vTaskDelayUntil(&last_wake, period);
    }
}

esp_err_t cyd_pad_uart_init(void)
{
    if (s_started) {
        return ESP_OK;
    }
    cyd_pad_uart_logic_init(&s_logic);

    const uart_config_t cfg = {
        .baud_rate = CONFIG_CYD_PAD_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    /* No TX buffer: uart_write_bytes() copies the 7-byte request into the FIFO. */
    esp_err_t err = uart_driver_install(PORT, RX_BUF_BYTES, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "uart_driver_install failed: %s; pad disabled", esp_err_to_name(err));
        return ESP_OK;
    }
    err = uart_param_config(PORT, &cfg);
    if (err == ESP_OK) {
        err = uart_set_pin(PORT, CONFIG_CYD_PAD_UART_TX_GPIO, CONFIG_CYD_PAD_UART_RX_GPIO,
                           UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    }
    if (err == ESP_OK) {
        /* Unplugged cable: keep RX idle-high instead of reading noise. */
        err = gpio_set_pull_mode(CONFIG_CYD_PAD_UART_RX_GPIO, GPIO_PULLUP_ONLY);
    }
    if (err == ESP_OK) {
        err = uart_set_rx_timeout(PORT, RX_TOUT_SYMBOLS);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "UART setup failed: %s; pad disabled", esp_err_to_name(err));
        uart_driver_delete(PORT);
        return ESP_OK;
    }

    s_started = true;
    if (xTaskCreatePinnedToCore(pad_task, "cyd_pad_uart", TASK_STACK, NULL, TASK_PRIO, NULL,
                                TASK_CORE) != pdPASS) {
        s_started = false;
        ESP_LOGW(TAG, "input task not created; pad disabled");
        uart_driver_delete(PORT);
        return ESP_OK;
    }
    return ESP_OK;
}

uint32_t cyd_pad_uart_read(void)
{
    if (!s_started) {
        return 0;
    }
    taskENTER_CRITICAL(&s_lock);
    const uint32_t r = cyd_pad_uart_logic_read(&s_logic);
    taskEXIT_CRITICAL(&s_lock);
    return r;
}

bool cyd_pad_uart_connected(void)
{
    if (!s_started) {
        return false;
    }
    taskENTER_CRITICAL(&s_lock);
    const bool c = s_logic.connected;
    taskEXIT_CRITICAL(&s_lock);
    return c;
}

uint32_t cyd_pad_uart_error_count(void)
{
    if (!s_started) {
        return 0;
    }
    taskENTER_CRITICAL(&s_lock);
    const uint32_t e = cyd_pad_uart_logic_error_count(&s_logic);
    taskEXIT_CRITICAL(&s_lock);
    return e;
}

#else /* disabled */

esp_err_t cyd_pad_uart_init(void) { return ESP_OK; }
uint32_t cyd_pad_uart_read(void) { return 0; }
bool cyd_pad_uart_connected(void) { return false; }
uint32_t cyd_pad_uart_error_count(void) { return 0; }

#endif
