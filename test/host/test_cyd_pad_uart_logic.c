/* cyd_pad_uart_logic: shared state, connect/disconnect, retry timing, counters,
 * reply classification. */
#include <stdint.h>
#include "cyd_pad_uart_logic.h"
#include "ge_core.h"
#include "pad_proto.h"
#include "test_support.h"

#define OK CYD_PAD_UART_RESULT_OK
#define TIMEOUT CYD_PAD_UART_RESULT_TIMEOUT
#define LIMIT CYD_PAD_UART_FAIL_LIMIT

static void connected_state(cyd_pad_uart_logic_t *s)
{
    cyd_pad_uart_logic_init(s);
    cyd_pad_uart_logic_retry_started(s, 0);
    cyd_pad_uart_logic_connected(s);
}

static void test_init_state(void)
{
    cyd_pad_uart_logic_t s;
    cyd_pad_uart_logic_init(&s);
    CHECK(!s.connected);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), 0);
    CHECK_EQ_INT(cyd_pad_uart_logic_error_count(&s), 0);
    CHECK(cyd_pad_uart_logic_retry_due(&s, 0));
    CHECK(cyd_pad_uart_logic_retry_due(&s, 12345));
}

/* docs/uart_pad.md Shared State: A pressed at 5 ms, released at 13 ms, ticks at 0 / 16.7 / 33.3 ms. */
static void test_short_tap_seen_once(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), 0); /* T0 */
    CHECK_EQ_INT(cyd_pad_uart_logic_poll_result(&s, OK, GE_BTN_A), CYD_PAD_UART_EVENT_NONE);
    cyd_pad_uart_logic_poll_result(&s, OK, GE_BTN_A);
    cyd_pad_uart_logic_poll_result(&s, OK, 0);
    cyd_pad_uart_logic_poll_result(&s, OK, 0);
    CHECK_EQ_INT(s.held, 0);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), GE_BTN_A); /* T1: pressed */
    cyd_pad_uart_logic_poll_result(&s, OK, 0);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), 0); /* T2: released */
}

static void test_held_passthrough(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    const uint32_t m = GE_BTN_UP | GE_BTN_B;
    cyd_pad_uart_logic_poll_result(&s, OK, m);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), m);
    cyd_pad_uart_logic_poll_result(&s, OK, m);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), m); /* still held, not re-accumulated */
    CHECK_EQ_INT(s.pressed_since_read, 0);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), m); /* no new read: last held */
    cyd_pad_uart_logic_poll_result(&s, OK, GE_BTN_UP);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), GE_BTN_UP);
}

static void test_accumulator_cleared_on_read(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    cyd_pad_uart_logic_update(&s, GE_BTN_C);
    cyd_pad_uart_logic_update(&s, 0);
    cyd_pad_uart_logic_update(&s, GE_BTN_D);
    cyd_pad_uart_logic_update(&s, 0);
    CHECK_EQ_INT(s.pressed_since_read, GE_BTN_C | GE_BTN_D);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), GE_BTN_C | GE_BTN_D);
    CHECK_EQ_INT(s.pressed_since_read, 0);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), 0);
}

static void test_disconnect_after_limit(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    cyd_pad_uart_logic_retry_started(&s, 500);
    cyd_pad_uart_logic_poll_result(&s, OK, GE_BTN_LEFT); /* held */
    cyd_pad_uart_logic_update(&s, GE_BTN_LEFT | GE_BTN_E); /* E pending in the accumulator */
    for (uint32_t i = 1; i < LIMIT; i++) {
        CHECK_EQ_INT(cyd_pad_uart_logic_poll_result(&s, TIMEOUT, 0), CYD_PAD_UART_EVENT_NONE);
        CHECK(s.connected);
    }
    /* a shorter dropout keeps the previous held */
    CHECK_EQ_INT(s.held, GE_BTN_LEFT | GE_BTN_E);
    CHECK(!cyd_pad_uart_logic_retry_due(&s, 100000));
    CHECK_EQ_INT(cyd_pad_uart_logic_poll_result(&s, TIMEOUT, 0), CYD_PAD_UART_EVENT_DISCONNECTED);
    CHECK(!s.connected);
    CHECK_EQ_INT(s.held, 0);
    CHECK_EQ_INT(s.pressed_since_read, 0);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), 0);
    CHECK_EQ_INT(s.timeouts, LIMIT);
    /* a retry is due at once after a disconnect */
    CHECK(cyd_pad_uart_logic_retry_due(&s, 501));
    /* results while disconnected are ignored */
    CHECK_EQ_INT(cyd_pad_uart_logic_poll_result(&s, OK, GE_BTN_A), CYD_PAD_UART_EVENT_NONE);
    CHECK_EQ_INT(cyd_pad_uart_logic_poll_result(&s, TIMEOUT, 0), CYD_PAD_UART_EVENT_NONE);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), 0);
    CHECK_EQ_INT(s.timeouts, LIMIT);
}

static void test_success_resets_streak(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    for (int round = 0; round < 3; round++) {
        for (uint32_t i = 1; i < LIMIT; i++) {
            cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_SUM, 0);
        }
        CHECK(s.connected);
        cyd_pad_uart_logic_poll_result(&s, OK, 0);
        CHECK_EQ_INT(s.fail_streak, 0);
    }
    CHECK(s.connected);
    CHECK_EQ_INT(s.sum_errors, 3 * (LIMIT - 1));
}

static void test_reconnect_clears_state(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    for (uint32_t i = 0; i < LIMIT; i++) {
        cyd_pad_uart_logic_poll_result(&s, TIMEOUT, 0);
    }
    CHECK(!s.connected);
    cyd_pad_uart_logic_retry_started(&s, 2000);
    cyd_pad_uart_logic_connected(&s);
    CHECK(s.connected);
    CHECK_EQ_INT(s.fail_streak, 0);
    CHECK(!cyd_pad_uart_logic_retry_due(&s, 999999));
    cyd_pad_uart_logic_poll_result(&s, OK, GE_BTN_START);
    CHECK_EQ_INT(cyd_pad_uart_logic_read(&s), GE_BTN_START);
    /* counters survive a reconnect */
    CHECK_EQ_INT(s.timeouts, LIMIT);
}

static void test_retry_timing(void)
{
    cyd_pad_uart_logic_t s;
    cyd_pad_uart_logic_init(&s);
    CHECK(cyd_pad_uart_logic_retry_due(&s, 100));
    cyd_pad_uart_logic_retry_started(&s, 100);
    CHECK(!cyd_pad_uart_logic_retry_due(&s, 100));
    CHECK(!cyd_pad_uart_logic_retry_due(&s, 100 + CYD_PAD_UART_RETRY_MS - 1));
    CHECK(cyd_pad_uart_logic_retry_due(&s, 100 + CYD_PAD_UART_RETRY_MS));
    CHECK(cyd_pad_uart_logic_retry_due(&s, 100 + 5 * CYD_PAD_UART_RETRY_MS));

    /* across the 32-bit ms wraparound */
    const uint32_t t = UINT32_MAX - 200u;
    cyd_pad_uart_logic_retry_started(&s, t);
    CHECK(!cyd_pad_uart_logic_retry_due(&s, t + 500u)); /* wrapped, 500 ms later */
    CHECK(cyd_pad_uart_logic_retry_due(&s, t + CYD_PAD_UART_RETRY_MS));
}

static void test_counters(void)
{
    cyd_pad_uart_logic_t s;
    connected_state(&s);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_TIMEOUT, 0);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_SUM, 0);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_SUM, 0);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_BAD_STATUS, 0);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_BAD_STATUS, 0);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_BAD_STATUS, 0);
    cyd_pad_uart_logic_poll_result(&s, CYD_PAD_UART_RESULT_MALFORMED, 0);
    CHECK_EQ_INT(s.fail_streak, 7); /* every kind of failure counts toward the limit */
    cyd_pad_uart_logic_poll_result(&s, OK, 0);
    CHECK_EQ_INT(s.timeouts, 1);
    CHECK_EQ_INT(s.sum_errors, 2);
    CHECK_EQ_INT(s.bad_status, 3);
    CHECK_EQ_INT(s.malformed, 1);
    CHECK_EQ_INT(cyd_pad_uart_logic_error_count(&s), 7);
    CHECK_EQ_INT(s.fail_streak, 0);
}

static void test_switch_reply(void)
{
    uint32_t b = 0xDEAD;
    /* docs example: UP and A */
    const uint8_t ok[5] = { 0x01, 0x01, 0x00, 0x22, 0x00 };
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(ok, 5, &b), OK);
    CHECK_EQ_INT(b, GE_BTN_UP | GE_BTN_A);

    b = 0xDEAD;
    const uint8_t unknown[1] = { PAD_PROTO_STATUS_UNKNOWN_CMD };
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(unknown, 1, &b), CYD_PAD_UART_RESULT_BAD_STATUS);
    const uint8_t sum[1] = { PAD_PROTO_STATUS_SUM_ERROR };
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(sum, 1, &b), CYD_PAD_UART_RESULT_BAD_STATUS);
    const uint8_t param[2] = { 0x01, PAD_PROTO_REPORT_PARAM_ERROR };
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(param, 2, &b), CYD_PAD_UART_RESULT_BAD_STATUS);
    CHECK_EQ_INT(b, 0xDEAD);

    const uint8_t short4[4] = { 0x01, 0x01, 0x00, 0x22 };
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(short4, 4, &b), CYD_PAD_UART_RESULT_MALFORMED);
    const uint8_t long6[6] = { 0x01, 0x01, 0x00, 0x22, 0x00, 0x00 };
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(long6, 6, &b), CYD_PAD_UART_RESULT_MALFORMED);
    CHECK_EQ_INT(cyd_pad_uart_logic_switch_reply(ok, 0, &b), CYD_PAD_UART_RESULT_MALFORMED);
    CHECK_EQ_INT(b, 0xDEAD);
}

static void test_set_addr_reply(void)
{
    const uint8_t ok[2] = { 0x01, 0x01 };
    const uint8_t bad_report[2] = { 0x01, 0x02 };
    const uint8_t bad_status[1] = { 0x02 };
    const uint8_t longer[3] = { 0x01, 0x01, 0x00 };
    CHECK(cyd_pad_uart_logic_set_addr_reply_ok(ok, 2));
    CHECK(!cyd_pad_uart_logic_set_addr_reply_ok(bad_report, 2));
    CHECK(!cyd_pad_uart_logic_set_addr_reply_ok(bad_status, 1));
    CHECK(!cyd_pad_uart_logic_set_addr_reply_ok(longer, 3));
    CHECK(!cyd_pad_uart_logic_set_addr_reply_ok(NULL, 0));
}

int main(void)
{
    RUN(test_init_state);
    RUN(test_short_tap_seen_once);
    RUN(test_held_passthrough);
    RUN(test_accumulator_cleared_on_read);
    RUN(test_disconnect_after_limit);
    RUN(test_success_resets_streak);
    RUN(test_reconnect_clears_state);
    RUN(test_retry_timing);
    RUN(test_counters);
    RUN(test_switch_reply);
    RUN(test_set_addr_reply);
    return g_failures == 0 ? 0 : 1;
}
