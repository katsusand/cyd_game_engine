#pragma once

/*
 * pad_proto: codec for the UART pad protocol (JVS-like framing, docs/uart_pad.md).
 *
 * Shared by the CYD (cyd_pad_uart), the STM32C011 pad firmware and the host
 * tests, so it is plain C11 with no allocation, no stdio and no platform
 * headers. All buffers are fixed size.
 *
 * Packet:  E0 | DST | LEN | DATA... | SUM
 *   LEN = DATA bytes + 1 (SUM), SUM = (DST + LEN + DATA) & 0xFF, both on
 *   unescaped bytes. After SYNC, E0 is sent as D0 DF and D0 as D0 CF.
 *
 * Button mask: bit n == GE_BTN_* bit n (ge_core.h), ge_core.h is deliberately
 * not included (same convention as cyd_buttons_i2c_logic.h):
 *   0 UP, 1 DOWN, 2 LEFT, 3 RIGHT, 4 A, 5 B, 6 C, 7 D, 8 E, 9 F, 10 START, 11 SELECT
 * JVS player bytes (1 = pressed), see "Button Map":
 *   byte0: b7 START, b6 SERVICE (ignored), b5 UP, b4 DOWN, b3 LEFT, b2 RIGHT, b1 B1=A, b0 B2=B
 *   byte1: b7 B3=C, b6 B4=D, b5 B5=E, b4 B6=F, b3 B7=SELECT, b2..b0 B8..B10 (ignored)
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PAD_PROTO_SYNC 0xE0u
#define PAD_PROTO_ESC 0xD0u

#define PAD_PROTO_ADDR_HOST 0x00u
#define PAD_PROTO_ADDR_PAD 0x01u
#define PAD_PROTO_ADDR_BROADCAST 0xFFu

/* First byte of every reply DATA. */
#define PAD_PROTO_STATUS_OK 0x01u
#define PAD_PROTO_STATUS_UNKNOWN_CMD 0x02u
#define PAD_PROTO_STATUS_SUM_ERROR 0x03u
#define PAD_PROTO_STATUS_OVERFLOW 0x04u

/* Per-command result after STATUS_OK. */
#define PAD_PROTO_REPORT_OK 0x01u
#define PAD_PROTO_REPORT_PARAM_ERROR 0x02u

#define PAD_PROTO_CMD_RESET 0xF0u /* + PAD_PROTO_RESET_ARG */
#define PAD_PROTO_RESET_ARG 0xD9u
#define PAD_PROTO_CMD_SET_ADDR 0xF1u /* + addr */
#define PAD_PROTO_CMD_ID 0x10u
#define PAD_PROTO_CMD_FEATURES 0x14u
#define PAD_PROTO_CMD_SWITCH 0x20u /* + players + bytes per player */

#define PAD_PROTO_FEATURE_SWITCH 0x01u /* feature entry: 01 players buttons 00 */
#define PAD_PROTO_FEATURE_END 0x00u
#define PAD_PROTO_PLAYERS 1u
#define PAD_PROTO_SWITCH_BYTES 2u /* per player */
#define PAD_PROTO_BUTTONS 12u

#define PAD_PROTO_BUTTON_MASK 0x0FFFu /* bits 0..11 */

/*
 * Largest DATA (unescaped, without SUM) either side accepts or builds.
 * The biggest message is the ID reply: STATUS + REPORT + string + NUL.
 * 32 leaves room for an ID of up to PAD_PROTO_ID_MAX_LEN (29) characters
 * ("CYD-PAD;STM32C011;v1" is 20). Other replies: switch read 5, features 7;
 * requests are at most 3 bytes per command.
 */
#define PAD_PROTO_MAX_DATA 32u
#define PAD_PROTO_ID_MAX_LEN (PAD_PROTO_MAX_DATA - 3u) /* characters, NUL excluded */

/* Worst-case encoded packet: SYNC + every byte of DST, LEN, DATA, SUM escaped. */
#define PAD_PROTO_MAX_PACKET (1u + 2u * (PAD_PROTO_MAX_DATA + 3u))

/* Request DATA sizes built by the pad_proto_req_* helpers (at most 3). */
#define PAD_PROTO_REQ_MAX 3u

/* ---- Encoder ---- */

/*
 * Writes SYNC DST LEN DATA SUM (escaped after SYNC) to out. Returns the bytes
 * written, or 0 when it does not fit in cap or len > 254 (LEN would not fit
 * in one byte). data may be NULL when len is 0.
 */
size_t pad_proto_encode(uint8_t dst, const uint8_t *data, size_t len, uint8_t *out, size_t cap);

/* ---- Streaming decoder ---- */

typedef enum {
    PAD_PROTO_FEED_NONE = 0,     /* nothing complete yet */
    PAD_PROTO_FEED_PACKET,       /* dst / data / data_len hold a valid packet */
    PAD_PROTO_FEED_ERR_SUM,      /* packet complete but SUM mismatched; dropped */
    PAD_PROTO_FEED_ERR_OVERFLOW, /* LEN - 1 > PAD_PROTO_MAX_DATA; ignored until next SYNC */
    PAD_PROTO_FEED_ERR_FORMAT,   /* LEN == 0; ignored until next SYNC */
} pad_proto_feed_t;

/*
 * Fields are read-only for callers. dst, data and data_len are valid right
 * after feed() returned PAD_PROTO_FEED_PACKET and until the next feed().
 * A zero-initialized decoder is the same as a reset one.
 */
typedef struct {
    uint8_t state;    /* internal */
    uint8_t escape;   /* internal: previous byte was D0 */
    uint8_t pos;      /* internal: DATA bytes received */
    uint8_t sum;      /* internal: running SUM */
    uint8_t dst;      /* DST of the packet */
    uint8_t data_len; /* DATA bytes, SUM excluded (LEN - 1) */
    uint8_t data[PAD_PROTO_MAX_DATA];
} pad_proto_decoder_t;

/* Back to "waiting for SYNC". */
void pad_proto_decoder_reset(pad_proto_decoder_t *dec);

/*
 * Feeds one received byte. E0 always starts a new packet (also mid-escape
 * or mid-packet: what came before is dropped silently). Call it from an ISR
 * on the pad: it is a few compares, no loops.
 */
pad_proto_feed_t pad_proto_decoder_feed(pad_proto_decoder_t *dec, uint8_t byte);

/* ---- Button map ---- */

/* buttons (GE_BTN_* mask) -> JVS player bytes. Bits above 11 are ignored. */
void pad_proto_buttons_to_switch(uint32_t buttons, uint8_t out[2]);

/* JVS player bytes -> GE_BTN_* mask. SERVICE and B8..B10 are ignored. */
uint32_t pad_proto_switch_to_buttons(const uint8_t sw[2]);

/* ---- Host (CYD) side ---- */

/* Request DATA builders. out must hold PAD_PROTO_REQ_MAX bytes; return the size. */
size_t pad_proto_req_reset(uint8_t *out);    /* F0 D9, send to ADDR_BROADCAST */
size_t pad_proto_req_set_addr(uint8_t *out); /* F1 01, send to ADDR_BROADCAST */
size_t pad_proto_req_id(uint8_t *out);       /* 10, send to ADDR_PAD */
size_t pad_proto_req_features(uint8_t *out); /* 14, send to ADDR_PAD */
size_t pad_proto_req_switch(uint8_t *out);   /* 20 01 02, send to ADDR_PAD */

/*
 * Reply DATA parsers. All return false (outputs untouched) unless STATUS 01,
 * REPORT 01 and the exact expected shape.
 */

/* Exactly 01 01 sys p0 p1 (5 bytes). *buttons = GE_BTN_* mask. */
bool pad_proto_parse_switch_reply(const uint8_t *data, size_t len, uint32_t *buttons);

/* 01 01 "string" 00 [anything]. Copies the string into out (cap >= 1),
 * truncated if needed; out is always NUL-terminated on success. */
bool pad_proto_parse_id_reply(const uint8_t *data, size_t len, char *out, size_t cap);

/* 01 01 then 4-byte entries up to a 00 end byte. Returns true when the list is
 * well formed and has a switch entry (01 players buttons xx). */
bool pad_proto_parse_features_reply(const uint8_t *data, size_t len, uint8_t *players,
                                    uint8_t *buttons);

/* ---- Pad side ---- */

/* The pad handles DST 0x01 and 0xFF and ignores everything else. */
static inline bool pad_proto_pad_accepts(uint8_t dst)
{
    return dst == PAD_PROTO_ADDR_PAD || dst == PAD_PROTO_ADDR_BROADCAST;
}

typedef enum {
    PAD_PROTO_PAD_EVENT_NONE = 0,
    PAD_PROTO_PAD_EVENT_RESET, /* F0 D9 received: reset receive state, do not reply */
} pad_proto_pad_event_t;

/*
 * Runs the commands of one request DATA in order and builds the reply DATA
 * in reply (send it to ADDR_HOST). Returns the reply size; 0 means "send
 * nothing". reply is scratch space even when the result is 1 byte or 0.
 *   F0 D9     -> no reply at all (return 0, event RESET); what earlier
 *                commands built is dropped
 *   F0 other  -> REPORT 02
 *   F1 addr   -> REPORT 01 if addr == 1, else REPORT 02
 *   10        -> REPORT 01, id, NUL (id NULL = empty string)
 *   14        -> REPORT 01, 01 01 0C 00 00
 *   20 p b    -> REPORT 01, 00, 2 player bytes if p == 1 && b == 2, else REPORT 02
 *   unknown   -> the whole reply is STATUS 02 (later commands are not run)
 * A command whose parameters are cut off by the end of req gets REPORT 02 and
 * ends processing. If the reply does not fit in cap (or PAD_PROTO_MAX_DATA)
 * the whole reply is STATUS 04; returns 0 only when cap is 0.
 * For decoder errors the firmware may reply STATUS 03 (ERR_SUM) or 04
 * (ERR_OVERFLOW) itself as a 1-byte DATA.
 * event may be NULL.
 */
size_t pad_proto_pad_handle(const uint8_t *req, size_t req_len, uint32_t buttons, const char *id,
                            uint8_t *reply, size_t cap, pad_proto_pad_event_t *event);

#ifdef __cplusplus
}
#endif
