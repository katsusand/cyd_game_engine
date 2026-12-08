#include "cyd_pad_uart_logic.h"

#include <string.h>

#include "pad_proto.h"

void cyd_pad_uart_logic_init(cyd_pad_uart_logic_t *s)
{
    memset(s, 0, sizeof(*s));
    s->retry_pending = true;
}

void cyd_pad_uart_logic_update(cyd_pad_uart_logic_t *s, uint32_t buttons)
{
    s->pressed_since_read |= buttons & ~s->held;
    s->held = buttons;
}

uint32_t cyd_pad_uart_logic_read(cyd_pad_uart_logic_t *s)
{
    uint32_t r = s->held | s->pressed_since_read;
    s->pressed_since_read = 0;
    return r;
}

void cyd_pad_uart_logic_connected(cyd_pad_uart_logic_t *s)
{
    s->connected = true;
    s->fail_streak = 0;
    s->retry_pending = false;
    s->held = 0;
    s->pressed_since_read = 0;
}

cyd_pad_uart_event_t cyd_pad_uart_logic_poll_result(cyd_pad_uart_logic_t *s,
                                                    cyd_pad_uart_result_t result,
                                                    uint32_t buttons)
{
    if (!s->connected) {
        return CYD_PAD_UART_EVENT_NONE;
    }
    switch (result) {
    case CYD_PAD_UART_RESULT_OK:
        s->fail_streak = 0;
        cyd_pad_uart_logic_update(s, buttons);
        return CYD_PAD_UART_EVENT_NONE;
    case CYD_PAD_UART_RESULT_TIMEOUT:
        s->timeouts++;
        break;
    case CYD_PAD_UART_RESULT_SUM:
        s->sum_errors++;
        break;
    case CYD_PAD_UART_RESULT_BAD_STATUS:
        s->bad_status++;
        break;
    case CYD_PAD_UART_RESULT_MALFORMED:
    default:
        s->malformed++;
        break;
    }
    s->fail_streak++;
    if (s->fail_streak < CYD_PAD_UART_FAIL_LIMIT) {
        return CYD_PAD_UART_EVENT_NONE;
    }
    s->connected = false;
    s->fail_streak = 0;
    s->held = 0;
    s->pressed_since_read = 0;
    s->retry_pending = true;
    return CYD_PAD_UART_EVENT_DISCONNECTED;
}

bool cyd_pad_uart_logic_retry_due(const cyd_pad_uart_logic_t *s, uint32_t now_ms)
{
    if (s->connected) {
        return false;
    }
    return s->retry_pending || (uint32_t)(now_ms - s->last_try_ms) >= CYD_PAD_UART_RETRY_MS;
}

void cyd_pad_uart_logic_retry_started(cyd_pad_uart_logic_t *s, uint32_t now_ms)
{
    s->retry_pending = false;
    s->last_try_ms = now_ms;
}

uint32_t cyd_pad_uart_logic_error_count(const cyd_pad_uart_logic_t *s)
{
    return s->timeouts + s->sum_errors + s->bad_status + s->malformed;
}

cyd_pad_uart_result_t cyd_pad_uart_logic_switch_reply(const uint8_t *data, size_t len,
                                                      uint32_t *buttons)
{
    if (pad_proto_parse_switch_reply(data, len, buttons)) {
        return CYD_PAD_UART_RESULT_OK;
    }
    if (data != NULL && len >= 1 && data[0] != PAD_PROTO_STATUS_OK) {
        return CYD_PAD_UART_RESULT_BAD_STATUS;
    }
    if (data != NULL && len >= 2 && data[1] != PAD_PROTO_REPORT_OK) {
        return CYD_PAD_UART_RESULT_BAD_STATUS;
    }
    return CYD_PAD_UART_RESULT_MALFORMED;
}

bool cyd_pad_uart_logic_set_addr_reply_ok(const uint8_t *data, size_t len)
{
    return data != NULL && len == 2 && data[0] == PAD_PROTO_STATUS_OK &&
           data[1] == PAD_PROTO_REPORT_OK;
}
