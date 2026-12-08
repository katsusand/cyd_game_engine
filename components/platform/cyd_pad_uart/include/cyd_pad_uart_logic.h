#pragma once

/*
 * Pure-C state of the UART pad host side (docs/uart_pad.md, Host Behavior):
 * the state shared between the input task and the game task, the
 * connect / disconnect state machine, retry timing and error counters.
 * No ESP-IDF headers, no clock calls (time is passed in), no locking: the
 * caller (cyd_pad_uart.c) wraps every call in its own critical section.
 *
 * Button masks are GE_BTN_* bits, as returned by pad_proto_parse_switch_reply().
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Consecutive failed switch reads before the pad counts as disconnected
 * (25 x 4 ms = about 100 ms at the default poll period). */
#define CYD_PAD_UART_FAIL_LIMIT 25u

/* While disconnected, the init sequence is retried this often. */
#define CYD_PAD_UART_RETRY_MS 1000u

/* Outcome of one request / reply exchange. */
typedef enum {
    CYD_PAD_UART_RESULT_OK = 0,
    CYD_PAD_UART_RESULT_TIMEOUT,    /* no complete reply to the host in time */
    CYD_PAD_UART_RESULT_SUM,        /* reply SUM mismatch */
    CYD_PAD_UART_RESULT_BAD_STATUS, /* STATUS or REPORT other than 01 */
    CYD_PAD_UART_RESULT_MALFORMED,  /* framing error (LEN) or wrong reply shape */
} cyd_pad_uart_result_t;

typedef enum {
    CYD_PAD_UART_EVENT_NONE = 0,
    CYD_PAD_UART_EVENT_DISCONNECTED, /* reached CYD_PAD_UART_FAIL_LIMIT just now */
} cyd_pad_uart_event_t;

typedef struct {
    /* Shared with the game task. */
    uint32_t held;               /* last good switch read */
    uint32_t pressed_since_read; /* 0 -> 1 bits since the last read() */

    /* Connection, input task only. */
    bool connected;
    uint32_t fail_streak;  /* consecutive failed switch reads */
    bool retry_pending;    /* true: next retry_due() is true at once */
    uint32_t last_try_ms;  /* start of the last init attempt */

    /* Counters (switch reads only), never reset. */
    uint32_t timeouts;
    uint32_t sum_errors;
    uint32_t bad_status;
    uint32_t malformed;
} cyd_pad_uart_logic_t;

/* Disconnected, nothing held, counters 0, a retry due at once. */
void cyd_pad_uart_logic_init(cyd_pad_uart_logic_t *s);

/* ---- Shared state ---- */

/* New button state from a good switch read: held = buttons, and bits that
 * went 0 -> 1 are ORed into pressed_since_read. */
void cyd_pad_uart_logic_update(cyd_pad_uart_logic_t *s, uint32_t buttons);

/* Game task, once per tick: returns held | pressed_since_read and clears
 * pressed_since_read. 0 while disconnected. */
uint32_t cyd_pad_uart_logic_read(cyd_pad_uart_logic_t *s);

/* ---- Connection ---- */

/* The init sequence got an answer: connected, failure streak 0, held and
 * pressed_since_read 0 (the first switch read fills them). */
void cyd_pad_uart_logic_connected(cyd_pad_uart_logic_t *s);

/* Result of one switch read while connected. OK resets the failure streak and
 * updates the shared state; any other result is counted and, at the
 * CYD_PAD_UART_FAIL_LIMIT-th failure in a row, disconnects: held and
 * pressed_since_read are cleared (nothing stays pressed) and a retry is due
 * at once. Shorter dropouts keep the previous held. Ignored while
 * disconnected (returns NONE). */
cyd_pad_uart_event_t cyd_pad_uart_logic_poll_result(cyd_pad_uart_logic_t *s,
                                                    cyd_pad_uart_result_t result,
                                                    uint32_t buttons);

/* True when disconnected and an init attempt is due: at once after init or a
 * disconnect, then CYD_PAD_UART_RETRY_MS after the last attempt started.
 * now_ms is a free-running ms clock; wraparound is handled. */
bool cyd_pad_uart_logic_retry_due(const cyd_pad_uart_logic_t *s, uint32_t now_ms);

/* Call when an init attempt starts at now_ms. */
void cyd_pad_uart_logic_retry_started(cyd_pad_uart_logic_t *s, uint32_t now_ms);

/* timeouts + sum_errors + bad_status + malformed. */
uint32_t cyd_pad_uart_logic_error_count(const cyd_pad_uart_logic_t *s);

/* ---- Reply checks not covered by pad_proto ---- */

/* Reply DATA of a switch read (20 01 02) -> result. OK (and *buttons set,
 * GE_BTN_* mask) only for the exact pad_proto_parse_switch_reply() shape;
 * STATUS or REPORT other than 01 -> BAD_STATUS; anything else -> MALFORMED
 * (*buttons untouched). */
cyd_pad_uart_result_t cyd_pad_uart_logic_switch_reply(const uint8_t *data, size_t len,
                                                      uint32_t *buttons);

/* Reply DATA of F1 (set address): true for exactly STATUS 01, REPORT 01. */
bool cyd_pad_uart_logic_set_addr_reply_ok(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
