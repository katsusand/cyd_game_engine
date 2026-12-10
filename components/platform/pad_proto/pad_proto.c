#include "pad_proto.h"

#include <string.h>

/* ---- Encoder ---- */

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t n;
    bool ok;
} enc_t;

static void put_raw(enc_t *e, uint8_t b)
{
    if (e->n >= e->cap) {
        e->ok = false;
        return;
    }
    e->out[e->n++] = b;
}

static void put_escaped(enc_t *e, uint8_t b)
{
    if (b == PAD_PROTO_SYNC || b == PAD_PROTO_ESC) {
        put_raw(e, PAD_PROTO_ESC);
        put_raw(e, (uint8_t)(b - 1u));
    } else {
        put_raw(e, b);
    }
}

size_t pad_proto_encode(uint8_t dst, const uint8_t *data, size_t len, uint8_t *out, size_t cap)
{
    if (!out || len > 254u || (len > 0 && !data)) {
        return 0;
    }
    enc_t e = { out, cap, 0, true };
    const uint8_t n = (uint8_t)(len + 1u);
    uint8_t sum = (uint8_t)(dst + n);
    put_raw(&e, PAD_PROTO_SYNC);
    put_escaped(&e, dst);
    put_escaped(&e, n);
    for (size_t i = 0; i < len; i++) {
        sum = (uint8_t)(sum + data[i]);
        put_escaped(&e, data[i]);
    }
    put_escaped(&e, sum);
    return e.ok ? e.n : 0;
}

/* ---- Streaming decoder ---- */

enum {
    ST_IDLE = 0, /* waiting for SYNC (also after an error) */
    ST_DST,
    ST_LEN,
    ST_DATA, /* DATA bytes, then SUM */
};

void pad_proto_decoder_reset(pad_proto_decoder_t *dec)
{
    memset(dec, 0, sizeof *dec);
}

pad_proto_feed_t pad_proto_decoder_feed(pad_proto_decoder_t *dec, uint8_t byte)
{
    if (byte == PAD_PROTO_SYNC) {
        dec->state = ST_DST;
        dec->escape = 0;
        return PAD_PROTO_FEED_NONE;
    }
    if (dec->state == ST_IDLE) {
        return PAD_PROTO_FEED_NONE;
    }
    if (dec->escape) {
        dec->escape = 0;
        byte = (uint8_t)(byte + 1u);
    } else if (byte == PAD_PROTO_ESC) {
        dec->escape = 1;
        return PAD_PROTO_FEED_NONE;
    }

    switch (dec->state) {
    case ST_DST:
        dec->dst = byte;
        dec->sum = byte;
        dec->state = ST_LEN;
        return PAD_PROTO_FEED_NONE;
    case ST_LEN:
        dec->sum = (uint8_t)(dec->sum + byte);
        if (byte == 0) {
            dec->state = ST_IDLE;
            return PAD_PROTO_FEED_ERR_FORMAT;
        }
        if ((unsigned)byte - 1u > PAD_PROTO_MAX_DATA) {
            dec->state = ST_IDLE;
            return PAD_PROTO_FEED_ERR_OVERFLOW;
        }
        dec->data_len = (uint8_t)(byte - 1u);
        dec->pos = 0;
        dec->state = ST_DATA;
        return PAD_PROTO_FEED_NONE;
    default: /* ST_DATA */
        if (dec->pos < dec->data_len) {
            dec->data[dec->pos++] = byte;
            dec->sum = (uint8_t)(dec->sum + byte);
            return PAD_PROTO_FEED_NONE;
        }
        dec->state = ST_IDLE;
        return byte == dec->sum ? PAD_PROTO_FEED_PACKET : PAD_PROTO_FEED_ERR_SUM;
    }
}

/* ---- Button map ---- */

/* For GE_BTN bit n: JVS position as byte * 8 + bit. */
static const uint8_t k_jvs_pos[PAD_PROTO_BUTTONS] = {
    5,  /* UP     byte0 b5 */
    4,  /* DOWN   byte0 b4 */
    3,  /* LEFT   byte0 b3 */
    2,  /* RIGHT  byte0 b2 */
    1,  /* A      byte0 b1 (B1) */
    0,  /* B      byte0 b0 (B2) */
    15, /* C      byte1 b7 (B3) */
    14, /* D      byte1 b6 (B4) */
    13, /* E      byte1 b5 (B5) */
    12, /* F      byte1 b4 (B6) */
    7,  /* START  byte0 b7 */
    11, /* SELECT byte1 b3 (B7) */
};

void pad_proto_buttons_to_switch(uint32_t buttons, uint8_t out[2])
{
    out[0] = 0;
    out[1] = 0;
    for (unsigned i = 0; i < PAD_PROTO_BUTTONS; i++) {
        if (buttons & (1u << i)) {
            const uint8_t p = k_jvs_pos[i];
            out[p >> 3] |= (uint8_t)(1u << (p & 7u));
        }
    }
}

uint32_t pad_proto_switch_to_buttons(const uint8_t sw[2])
{
    uint32_t buttons = 0;
    for (unsigned i = 0; i < PAD_PROTO_BUTTONS; i++) {
        const uint8_t p = k_jvs_pos[i];
        if (sw[p >> 3] & (1u << (p & 7u))) {
            buttons |= 1u << i;
        }
    }
    return buttons;
}

/* ---- Host side ---- */

size_t pad_proto_req_reset(uint8_t *out)
{
    out[0] = PAD_PROTO_CMD_RESET;
    out[1] = PAD_PROTO_RESET_ARG;
    return 2;
}

size_t pad_proto_req_set_addr(uint8_t *out)
{
    out[0] = PAD_PROTO_CMD_SET_ADDR;
    out[1] = PAD_PROTO_ADDR_PAD;
    return 2;
}

size_t pad_proto_req_id(uint8_t *out)
{
    out[0] = PAD_PROTO_CMD_ID;
    return 1;
}

size_t pad_proto_req_features(uint8_t *out)
{
    out[0] = PAD_PROTO_CMD_FEATURES;
    return 1;
}

size_t pad_proto_req_switch(uint8_t *out)
{
    out[0] = PAD_PROTO_CMD_SWITCH;
    out[1] = PAD_PROTO_PLAYERS;
    out[2] = PAD_PROTO_SWITCH_BYTES;
    return 3;
}

static bool reply_ok(const uint8_t *data, size_t len)
{
    return data && len >= 2 && data[0] == PAD_PROTO_STATUS_OK && data[1] == PAD_PROTO_REPORT_OK;
}

bool pad_proto_parse_switch_reply(const uint8_t *data, size_t len, uint32_t *buttons)
{
    if (!reply_ok(data, len) || len != 5 || !buttons) {
        return false;
    }
    *buttons = pad_proto_switch_to_buttons(&data[3]);
    return true;
}

bool pad_proto_parse_id_reply(const uint8_t *data, size_t len, char *out, size_t cap)
{
    if (!reply_ok(data, len) || !out || cap == 0) {
        return false;
    }
    const uint8_t *s = &data[2];
    const uint8_t *nul = memchr(s, 0, len - 2);
    if (!nul) {
        return false;
    }
    size_t n = (size_t)(nul - s);
    if (n > cap - 1) {
        n = cap - 1;
    }
    memcpy(out, s, n);
    out[n] = '\0';
    return true;
}

bool pad_proto_parse_features_reply(const uint8_t *data, size_t len, uint8_t *players,
                                    uint8_t *buttons)
{
    if (!reply_ok(data, len)) {
        return false;
    }
    bool found = false;
    uint8_t p = 0;
    uint8_t b = 0;
    size_t i = 2;
    while (i < len && data[i] != PAD_PROTO_FEATURE_END) {
        if (len - i < 4) {
            return false; /* cut-off entry */
        }
        if (data[i] == PAD_PROTO_FEATURE_SWITCH && !found) {
            found = true;
            p = data[i + 1];
            b = data[i + 2];
        }
        i += 4;
    }
    if (i >= len || !found) {
        return false; /* no end byte, or no switch entry */
    }
    if (players) {
        *players = p;
    }
    if (buttons) {
        *buttons = b;
    }
    return true;
}

/* ---- Pad side ---- */

static const uint8_t k_features[] = {
    PAD_PROTO_FEATURE_SWITCH, PAD_PROTO_PLAYERS, PAD_PROTO_BUTTONS, 0x00, PAD_PROTO_FEATURE_END,
};

size_t pad_proto_pad_handle(const uint8_t *req, size_t req_len, uint32_t buttons, const char *id,
                            uint8_t *reply, size_t cap, pad_proto_pad_event_t *event)
{
    if (event) {
        *event = PAD_PROTO_PAD_EVENT_NONE;
    }
    if (!reply || cap == 0) {
        return 0;
    }
    const size_t limit = cap < PAD_PROTO_MAX_DATA ? cap : PAD_PROTO_MAX_DATA;
    size_t n = 0;
    bool overflow = false;
#define PUT(b)                         \
    do {                               \
        if (n < limit) {               \
            reply[n++] = (uint8_t)(b); \
        } else {                       \
            overflow = true;           \
        }                              \
    } while (0)

    PUT(PAD_PROTO_STATUS_OK);
    size_t i = 0;
    while (req && i < req_len) {
        const uint8_t cmd = req[i];
        const size_t left = req_len - i - 1u; /* parameter bytes available */
        switch (cmd) {
        case PAD_PROTO_CMD_RESET:
            if (left < 1) {
                goto truncated;
            }
            if (req[i + 1] == PAD_PROTO_RESET_ARG) {
                if (event) {
                    *event = PAD_PROTO_PAD_EVENT_RESET;
                }
                return 0;
            }
            PUT(PAD_PROTO_REPORT_PARAM_ERROR);
            i += 2;
            break;
        case PAD_PROTO_CMD_SET_ADDR:
            if (left < 1) {
                goto truncated;
            }
            PUT(req[i + 1] == PAD_PROTO_ADDR_PAD ? PAD_PROTO_REPORT_OK : PAD_PROTO_REPORT_PARAM_ERROR);
            i += 2;
            break;
        case PAD_PROTO_CMD_ID: {
            PUT(PAD_PROTO_REPORT_OK);
            const char *s = id ? id : "";
            do {
                PUT(*s);
            } while (*s++ != '\0' && !overflow);
            i += 1;
            break;
        }
        case PAD_PROTO_CMD_FEATURES:
            PUT(PAD_PROTO_REPORT_OK);
            for (size_t k = 0; k < sizeof k_features; k++) {
                PUT(k_features[k]);
            }
            i += 1;
            break;
        case PAD_PROTO_CMD_SWITCH:
            if (left < 2) {
                goto truncated;
            }
            if (req[i + 1] == PAD_PROTO_PLAYERS && req[i + 2] == PAD_PROTO_SWITCH_BYTES) {
                uint8_t sw[2];
                pad_proto_buttons_to_switch(buttons, sw);
                PUT(PAD_PROTO_REPORT_OK);
                PUT(0x00); /* system byte */
                PUT(sw[0]);
                PUT(sw[1]);
            } else {
                PUT(PAD_PROTO_REPORT_PARAM_ERROR);
            }
            i += 3;
            break;
        default:
            reply[0] = PAD_PROTO_STATUS_UNKNOWN_CMD;
            return 1;
        }
    }
    goto done;

truncated:
    PUT(PAD_PROTO_REPORT_PARAM_ERROR);

done:
#undef PUT
    if (overflow) {
        reply[0] = PAD_PROTO_STATUS_OVERFLOW;
        return 1;
    }
    return n;
}
