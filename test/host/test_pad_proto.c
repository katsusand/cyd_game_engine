/* pad_proto: encode/decode, escaping, button map, host parsers, pad commands. */
#include <stdint.h>
#include <string.h>
#include "ge_core.h"
#include "pad_proto.h"
#include "test_support.h"

#define CHECK_BYTES(actual, actual_len, expected)                                  \
    do {                                                                           \
        CHECK_EQ_INT((actual_len), sizeof(expected));                              \
        if ((size_t)(actual_len) == sizeof(expected)) {                            \
            CHECK(memcmp((actual), (expected), sizeof(expected)) == 0);            \
        }                                                                          \
    } while (0)

/* Feeds len bytes; returns the last non-NONE result (NONE if there was none)
 * and counts PACKET results in *packets (may be NULL). */
static pad_proto_feed_t feed_all(pad_proto_decoder_t *dec, const uint8_t *bytes, size_t len,
                                 int *packets)
{
    pad_proto_feed_t last = PAD_PROTO_FEED_NONE;
    for (size_t i = 0; i < len; i++) {
        pad_proto_feed_t r = pad_proto_decoder_feed(dec, bytes[i]);
        if (r != PAD_PROTO_FEED_NONE) {
            last = r;
            if (r == PAD_PROTO_FEED_PACKET && packets) {
                ++*packets;
            }
        }
    }
    return last;
}

/* ---- Doc examples ---- */

static const uint8_t k_ex_req[] = { 0xE0, 0x01, 0x04, 0x20, 0x01, 0x02, 0x28 };
static const uint8_t k_ex_reply[] = { 0xE0, 0x00, 0x06, 0x01, 0x01, 0x00, 0x22, 0x00, 0x2A };

static void test_doc_example_request(void)
{
    uint8_t data[PAD_PROTO_REQ_MAX];
    const size_t dlen = pad_proto_req_switch(data);
    uint8_t out[PAD_PROTO_MAX_PACKET];
    const size_t n = pad_proto_encode(PAD_PROTO_ADDR_PAD, data, dlen, out, sizeof out);
    CHECK_BYTES(out, n, k_ex_req);

    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    for (size_t i = 0; i + 1 < sizeof k_ex_req; i++) {
        CHECK_EQ_INT(pad_proto_decoder_feed(&dec, k_ex_req[i]), PAD_PROTO_FEED_NONE);
    }
    CHECK_EQ_INT(pad_proto_decoder_feed(&dec, k_ex_req[sizeof k_ex_req - 1]),
                 PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(dec.dst, 0x01);
    const uint8_t want[] = { 0x20, 0x01, 0x02 };
    CHECK_BYTES(dec.data, dec.data_len, want);
}

static void test_doc_example_reply(void)
{
    uint8_t data[PAD_PROTO_MAX_DATA];
    const uint8_t req[] = { 0x20, 0x01, 0x02 };
    const size_t dlen = pad_proto_pad_handle(req, sizeof req, GE_BTN_UP | GE_BTN_A, "x", data,
                                             sizeof data, NULL);
    uint8_t out[PAD_PROTO_MAX_PACKET];
    const size_t n = pad_proto_encode(PAD_PROTO_ADDR_HOST, data, dlen, out, sizeof out);
    CHECK_BYTES(out, n, k_ex_reply);

    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    int packets = 0;
    CHECK_EQ_INT(feed_all(&dec, k_ex_reply, sizeof k_ex_reply, &packets), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(packets, 1);
    CHECK_EQ_INT(dec.dst, 0x00);
    uint32_t buttons = 0;
    CHECK(pad_proto_parse_switch_reply(dec.data, dec.data_len, &buttons));
    CHECK_EQ_INT(buttons, GE_BTN_UP | GE_BTN_A);
}

/* ---- Encoder / escaping ---- */

static void check_no_raw_sync(const uint8_t *p, size_t n)
{
    CHECK(n > 0 && p[0] == 0xE0);
    for (size_t i = 1; i < n; i++) {
        CHECK(p[i] != 0xE0);
    }
}

static void test_escape_data(void)
{
    const uint8_t data[] = { 0xE0, 0xD0, 0x01, 0xDF, 0xCF };
    uint8_t out[PAD_PROTO_MAX_PACKET];
    const size_t n = pad_proto_encode(0x01, data, sizeof data, out, sizeof out);
    /* SUM = 01 + 06 + E0 + D0 + 01 + DF + CF = 0x366 -> 0x66 */
    const uint8_t want[] = { 0xE0, 0x01, 0x06, 0xD0, 0xDF, 0xD0, 0xCF, 0x01, 0xDF, 0xCF, 0x66 };
    CHECK_BYTES(out, n, want);
    check_no_raw_sync(out, n);

    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    CHECK_EQ_INT(feed_all(&dec, out, n, NULL), PAD_PROTO_FEED_PACKET);
    CHECK_BYTES(dec.data, dec.data_len, data);
}

static void test_escape_dst_len_sum(void)
{
    /* SUM == E0: 01 + 02 + DD = E0 */
    {
        const uint8_t data[] = { 0xDD };
        uint8_t out[PAD_PROTO_MAX_PACKET];
        const size_t n = pad_proto_encode(0x01, data, 1, out, sizeof out);
        const uint8_t want[] = { 0xE0, 0x01, 0x02, 0xDD, 0xD0, 0xDF };
        CHECK_BYTES(out, n, want);
        pad_proto_decoder_t dec = { 0 };
        CHECK_EQ_INT(feed_all(&dec, out, n, NULL), PAD_PROTO_FEED_PACKET);
        CHECK_BYTES(dec.data, dec.data_len, data);
    }
    /* SUM == D0: 01 + 02 + CD = D0 */
    {
        const uint8_t data[] = { 0xCD };
        uint8_t out[PAD_PROTO_MAX_PACKET];
        const size_t n = pad_proto_encode(0x01, data, 1, out, sizeof out);
        const uint8_t want[] = { 0xE0, 0x01, 0x02, 0xCD, 0xD0, 0xCF };
        CHECK_BYTES(out, n, want);
        pad_proto_decoder_t dec = { 0 };
        CHECK_EQ_INT(feed_all(&dec, out, n, NULL), PAD_PROTO_FEED_PACKET);
    }
    /* DST == E0 and LEN == D0 are escaped too (LEN D0 is over MAX_DATA, so
     * only check the encoding). */
    {
        uint8_t data[0xCF];
        memset(data, 0x11, sizeof data);
        static uint8_t out[1 + 2 * (sizeof data + 3)];
        const size_t n = pad_proto_encode(0xE0, data, sizeof data, out, sizeof out);
        CHECK(n > 5);
        CHECK_EQ_INT(out[1], 0xD0);
        CHECK_EQ_INT(out[2], 0xDF);
        CHECK_EQ_INT(out[3], 0xD0);
        CHECK_EQ_INT(out[4], 0xCF);
        check_no_raw_sync(out, n);
    }
}

static void test_escape_roundtrip_all_values(void)
{
    /* Every byte value through DATA, in packets of PAD_PROTO_MAX_DATA. */
    for (int base = 0; base < 256; base += (int)PAD_PROTO_MAX_DATA) {
        uint8_t data[PAD_PROTO_MAX_DATA];
        for (size_t i = 0; i < sizeof data; i++) {
            data[i] = (uint8_t)(base + (int)i);
        }
        uint8_t out[PAD_PROTO_MAX_PACKET];
        const size_t n = pad_proto_encode((uint8_t)base, data, sizeof data, out, sizeof out);
        CHECK(n > 0);
        check_no_raw_sync(out, n);
        pad_proto_decoder_t dec;
        pad_proto_decoder_reset(&dec);
        CHECK_EQ_INT(feed_all(&dec, out, n, NULL), PAD_PROTO_FEED_PACKET);
        CHECK_EQ_INT(dec.dst, (uint8_t)base);
        CHECK_BYTES(dec.data, dec.data_len, data);
    }
}

static void test_encode_limits(void)
{
    const uint8_t data[] = { 0x10 };
    uint8_t out[16];
    /* E0 01 02 10 13 = 5 bytes */
    CHECK_EQ_INT(pad_proto_encode(0x01, data, 1, out, 5), 5);
    CHECK_EQ_INT(pad_proto_encode(0x01, data, 1, out, 4), 0);
    CHECK_EQ_INT(pad_proto_encode(0x01, data, 1, out, 0), 0);
    /* escaped SUM needs one more byte */
    const uint8_t e[] = { 0xDD };
    CHECK_EQ_INT(pad_proto_encode(0x01, e, 1, out, 5), 0);
    CHECK_EQ_INT(pad_proto_encode(0x01, e, 1, out, 6), 6);
    /* empty DATA: E0 01 01 02 */
    const uint8_t want[] = { 0xE0, 0x01, 0x01, 0x02 };
    const size_t n = pad_proto_encode(0x01, NULL, 0, out, sizeof out);
    CHECK_BYTES(out, n, want);
    /* LEN must fit in a byte */
    static uint8_t big[255];
    static uint8_t big_out[2 * 260];
    CHECK_EQ_INT(pad_proto_encode(0x01, big, 255, big_out, sizeof big_out), 0);
    CHECK(pad_proto_encode(0x01, big, 254, big_out, sizeof big_out) > 0);
    CHECK_EQ_INT(PAD_PROTO_MAX_PACKET, 71);
}

/* ---- Decoder ---- */

static void test_decoder_sum_error(void)
{
    uint8_t bad[sizeof k_ex_req];
    memcpy(bad, k_ex_req, sizeof bad);
    bad[sizeof bad - 1] = 0x29;
    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    CHECK_EQ_INT(feed_all(&dec, bad, sizeof bad, NULL), PAD_PROTO_FEED_ERR_SUM);
    /* data bit flipped */
    memcpy(bad, k_ex_req, sizeof bad);
    bad[4] = 0x03;
    CHECK_EQ_INT(feed_all(&dec, bad, sizeof bad, NULL), PAD_PROTO_FEED_ERR_SUM);
    /* recovers on the next packet */
    int packets = 0;
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, &packets), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(packets, 1);
}

static void test_decoder_overflow_and_format(void)
{
    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    /* LEN - 1 == MAX_DATA is fine */
    uint8_t data[PAD_PROTO_MAX_DATA];
    memset(data, 0x42, sizeof data);
    uint8_t out[PAD_PROTO_MAX_PACKET];
    size_t n = pad_proto_encode(0x01, data, sizeof data, out, sizeof out);
    CHECK_EQ_INT(feed_all(&dec, out, n, NULL), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(dec.data_len, PAD_PROTO_MAX_DATA);

    /* one more is an overflow, reported at LEN; rest ignored until SYNC */
    uint8_t big[PAD_PROTO_MAX_DATA + 1];
    memset(big, 0x42, sizeof big);
    static uint8_t big_out[2 * (sizeof big + 4)];
    n = pad_proto_encode(0x01, big, sizeof big, big_out, sizeof big_out);
    CHECK(n > 0);
    CHECK_EQ_INT(pad_proto_decoder_feed(&dec, big_out[0]), PAD_PROTO_FEED_NONE);
    CHECK_EQ_INT(pad_proto_decoder_feed(&dec, big_out[1]), PAD_PROTO_FEED_NONE);
    CHECK_EQ_INT(pad_proto_decoder_feed(&dec, big_out[2]), PAD_PROTO_FEED_ERR_OVERFLOW);
    CHECK_EQ_INT(feed_all(&dec, big_out + 3, n - 3, NULL), PAD_PROTO_FEED_NONE);
    int packets = 0;
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, &packets), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(packets, 1);

    /* LEN 0 */
    const uint8_t zero[] = { 0xE0, 0x01, 0x00, 0x01, 0x02 };
    CHECK_EQ_INT(feed_all(&dec, zero, sizeof zero, NULL), PAD_PROTO_FEED_ERR_FORMAT);
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, NULL), PAD_PROTO_FEED_PACKET);

    /* LEN 1: empty DATA, valid */
    const uint8_t empty[] = { 0xE0, 0x01, 0x01, 0x02 };
    CHECK_EQ_INT(feed_all(&dec, empty, sizeof empty, NULL), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(dec.data_len, 0);
}

static void test_decoder_resync(void)
{
    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    /* garbage before SYNC, including D0 (no escape state while idle) */
    const uint8_t garbage[] = { 0x00, 0x28, 0xD0, 0xFF, 0x20, 0xD0 };
    CHECK_EQ_INT(feed_all(&dec, garbage, sizeof garbage, NULL), PAD_PROTO_FEED_NONE);
    int packets = 0;
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, &packets), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(packets, 1);

    /* E0 mid-packet: the cut packet is dropped silently */
    const uint8_t cut[] = { 0xE0, 0x01, 0x04, 0x20, 0x01 };
    packets = 0;
    CHECK_EQ_INT(feed_all(&dec, cut, sizeof cut, NULL), PAD_PROTO_FEED_NONE);
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, &packets), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(packets, 1);

    /* E0 mid-escape (right after D0) */
    const uint8_t esc[] = { 0xE0, 0x01, 0x04, 0x20, 0xD0 };
    packets = 0;
    CHECK_EQ_INT(feed_all(&dec, esc, sizeof esc, NULL), PAD_PROTO_FEED_NONE);
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, &packets), PAD_PROTO_FEED_PACKET);
    CHECK_EQ_INT(packets, 1);
    const uint8_t want[] = { 0x20, 0x01, 0x02 };
    CHECK_BYTES(dec.data, dec.data_len, want);

    /* E0 right after SYNC / DST */
    const uint8_t early[] = { 0xE0, 0xE0, 0x01, 0xE0 };
    CHECK_EQ_INT(feed_all(&dec, early, sizeof early, NULL), PAD_PROTO_FEED_NONE);
    CHECK_EQ_INT(feed_all(&dec, k_ex_req, sizeof k_ex_req, NULL), PAD_PROTO_FEED_PACKET);

    /* zero-initialized decoder works like a reset one */
    pad_proto_decoder_t z = { 0 };
    CHECK_EQ_INT(feed_all(&z, k_ex_reply, sizeof k_ex_reply, NULL), PAD_PROTO_FEED_PACKET);
}

static void test_decoder_back_to_back(void)
{
    uint8_t stream[64];
    size_t n = 0;
    const uint8_t a[] = { 0xE0, 0xD0, 0x05 };
    n += pad_proto_encode(0x01, a, sizeof a, stream + n, sizeof stream - n);
    memcpy(stream + n, k_ex_req, sizeof k_ex_req);
    n += sizeof k_ex_req;
    memcpy(stream + n, k_ex_reply, sizeof k_ex_reply);
    n += sizeof k_ex_reply;

    pad_proto_decoder_t dec;
    pad_proto_decoder_reset(&dec);
    int seen = 0;
    for (size_t i = 0; i < n; i++) {
        if (pad_proto_decoder_feed(&dec, stream[i]) != PAD_PROTO_FEED_PACKET) {
            continue;
        }
        ++seen;
        if (seen == 1) {
            CHECK_EQ_INT(dec.dst, 0x01);
            CHECK_BYTES(dec.data, dec.data_len, a);
        } else if (seen == 2) {
            CHECK_EQ_INT(dec.dst, 0x01);
            CHECK_EQ_INT(dec.data_len, 3);
        } else {
            CHECK_EQ_INT(dec.dst, 0x00);
            CHECK_EQ_INT(dec.data_len, 5);
        }
    }
    CHECK_EQ_INT(seen, 3);
}

/* ---- Button map ---- */

static void test_button_map(void)
{
    static const struct {
        uint32_t ge;
        uint8_t b0;
        uint8_t b1;
    } map[] = {
        { GE_BTN_START, 0x80, 0x00 }, { GE_BTN_UP, 0x20, 0x00 },    { GE_BTN_DOWN, 0x10, 0x00 },
        { GE_BTN_LEFT, 0x08, 0x00 },  { GE_BTN_RIGHT, 0x04, 0x00 }, { GE_BTN_A, 0x02, 0x00 },
        { GE_BTN_B, 0x01, 0x00 },     { GE_BTN_C, 0x00, 0x80 },     { GE_BTN_D, 0x00, 0x40 },
        { GE_BTN_E, 0x00, 0x20 },     { GE_BTN_F, 0x00, 0x10 },     { GE_BTN_SELECT, 0x00, 0x08 },
    };
    uint32_t all = 0;
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        uint8_t sw[2] = { 0xAA, 0xAA };
        pad_proto_buttons_to_switch(map[i].ge, sw);
        CHECK_EQ_INT(sw[0], map[i].b0);
        CHECK_EQ_INT(sw[1], map[i].b1);
        const uint8_t in[2] = { map[i].b0, map[i].b1 };
        CHECK_EQ_INT(pad_proto_switch_to_buttons(in), map[i].ge);
        all |= map[i].ge;
    }
    CHECK_EQ_INT(all, PAD_PROTO_BUTTON_MASK);

    uint8_t sw[2];
    pad_proto_buttons_to_switch(all, sw);
    CHECK_EQ_INT(sw[0], 0xBF); /* all but SERVICE */
    CHECK_EQ_INT(sw[1], 0xF8); /* B3..B7 */
    /* bits above SELECT are not sent */
    pad_proto_buttons_to_switch(0xFFFFF000u, sw);
    CHECK_EQ_INT(sw[0], 0);
    CHECK_EQ_INT(sw[1], 0);

    /* SERVICE (byte0 b6) and B8..B10 (byte1 b2..b0) are ignored */
    const uint8_t ignored[2] = { 0x40, 0x07 };
    CHECK_EQ_INT(pad_proto_switch_to_buttons(ignored), 0);
    const uint8_t full[2] = { 0xFF, 0xFF };
    CHECK_EQ_INT(pad_proto_switch_to_buttons(full), PAD_PROTO_BUTTON_MASK);

    /* every 12-bit mask round-trips */
    for (uint32_t m = 0; m <= PAD_PROTO_BUTTON_MASK; m++) {
        pad_proto_buttons_to_switch(m, sw);
        if (pad_proto_switch_to_buttons(sw) != m) {
            CHECK_EQ_INT(pad_proto_switch_to_buttons(sw), m);
            break;
        }
    }
}

/* ---- Host side ---- */

static void test_requests(void)
{
    uint8_t r[PAD_PROTO_REQ_MAX];
    const uint8_t reset[] = { 0xF0, 0xD9 };
    const uint8_t addr[] = { 0xF1, 0x01 };
    const uint8_t id[] = { 0x10 };
    const uint8_t feat[] = { 0x14 };
    const uint8_t sw[] = { 0x20, 0x01, 0x02 };
    size_t n = pad_proto_req_reset(r);
    CHECK_BYTES(r, n, reset);
    n = pad_proto_req_set_addr(r);
    CHECK_BYTES(r, n, addr);
    n = pad_proto_req_id(r);
    CHECK_BYTES(r, n, id);
    n = pad_proto_req_features(r);
    CHECK_BYTES(r, n, feat);
    n = pad_proto_req_switch(r);
    CHECK_BYTES(r, n, sw);

    CHECK(pad_proto_pad_accepts(0x01));
    CHECK(pad_proto_pad_accepts(0xFF));
    CHECK(!pad_proto_pad_accepts(0x00));
    CHECK(!pad_proto_pad_accepts(0x02));
}

static void test_parse_switch_reply(void)
{
    uint32_t b = 0x1234;
    const uint8_t ok[] = { 0x01, 0x01, 0x00, 0x80, 0x08 };
    CHECK(pad_proto_parse_switch_reply(ok, sizeof ok, &b));
    CHECK_EQ_INT(b, GE_BTN_START | GE_BTN_SELECT);

    b = 0x1234;
    const uint8_t status[] = { 0x02, 0x01, 0x00, 0x80, 0x08 };
    CHECK(!pad_proto_parse_switch_reply(status, sizeof status, &b));
    const uint8_t report[] = { 0x01, 0x02, 0x00, 0x80, 0x08 };
    CHECK(!pad_proto_parse_switch_reply(report, sizeof report, &b));
    CHECK(!pad_proto_parse_switch_reply(ok, 4, &b));
    const uint8_t longer[] = { 0x01, 0x01, 0x00, 0x80, 0x08, 0x00 };
    CHECK(!pad_proto_parse_switch_reply(longer, sizeof longer, &b));
    const uint8_t only_status[] = { 0x02 };
    CHECK(!pad_proto_parse_switch_reply(only_status, 1, &b));
    CHECK(!pad_proto_parse_switch_reply(NULL, 0, &b));
    CHECK_EQ_INT(b, 0x1234);
}

static void test_parse_id_reply(void)
{
    char out[32];
    const uint8_t ok[] = { 0x01, 0x01, 'P', 'A', 'D', 0x00 };
    CHECK(pad_proto_parse_id_reply(ok, sizeof ok, out, sizeof out));
    CHECK(strcmp(out, "PAD") == 0);
    /* truncated into a small buffer */
    char small[3] = { 'x', 'x', 'x' };
    CHECK(pad_proto_parse_id_reply(ok, sizeof ok, small, sizeof small));
    CHECK(strcmp(small, "PA") == 0);
    char one[1] = { 'x' };
    CHECK(pad_proto_parse_id_reply(ok, sizeof ok, one, 1));
    CHECK_EQ_INT(one[0], 0);
    /* empty string */
    const uint8_t empty[] = { 0x01, 0x01, 0x00 };
    CHECK(pad_proto_parse_id_reply(empty, sizeof empty, out, sizeof out));
    CHECK_EQ_INT(out[0], 0);
    /* no NUL inside the DATA */
    memcpy(out, "keep", 5);
    CHECK(!pad_proto_parse_id_reply(ok, sizeof ok - 1, out, sizeof out));
    const uint8_t bad[] = { 0x01, 0x02, 0x00 };
    CHECK(!pad_proto_parse_id_reply(bad, sizeof bad, out, sizeof out));
    CHECK(!pad_proto_parse_id_reply(ok, 2, out, sizeof out));
    CHECK(!pad_proto_parse_id_reply(ok, sizeof ok, out, 0));
    CHECK(strcmp(out, "keep") == 0);
}

static void test_parse_features_reply(void)
{
    uint8_t p = 0;
    uint8_t b = 0;
    const uint8_t ok[] = { 0x01, 0x01, 0x01, 0x01, 0x0C, 0x00, 0x00 };
    CHECK(pad_proto_parse_features_reply(ok, sizeof ok, &p, &b));
    CHECK_EQ_INT(p, 1);
    CHECK_EQ_INT(b, 12);
    /* switch entry after another entry */
    const uint8_t two[] = { 0x01, 0x01, 0x12, 0x08, 0x00, 0x00, 0x01, 0x02, 0x0D, 0x00, 0x00 };
    CHECK(pad_proto_parse_features_reply(two, sizeof two, &p, &b));
    CHECK_EQ_INT(p, 2);
    CHECK_EQ_INT(b, 13);
    /* no switch entry */
    const uint8_t none[] = { 0x01, 0x01, 0x12, 0x08, 0x00, 0x00, 0x00 };
    CHECK(!pad_proto_parse_features_reply(none, sizeof none, &p, &b));
    /* missing end byte / cut-off entry */
    CHECK(!pad_proto_parse_features_reply(ok, sizeof ok - 1, &p, &b));
    CHECK(!pad_proto_parse_features_reply(ok, 5, &p, &b));
    /* bad report */
    const uint8_t bad[] = { 0x01, 0x02, 0x01, 0x01, 0x0C, 0x00, 0x00 };
    CHECK(!pad_proto_parse_features_reply(bad, sizeof bad, &p, &b));
    CHECK_EQ_INT(p, 2);
    CHECK_EQ_INT(b, 13);
}

/* ---- Pad side ---- */

static size_t handle(const uint8_t *req, size_t len, uint32_t buttons, uint8_t *reply,
                     pad_proto_pad_event_t *ev)
{
    return pad_proto_pad_handle(req, len, buttons, "CYD-PAD;STM32C011;v1", reply,
                                PAD_PROTO_MAX_DATA, ev);
}

static void test_pad_commands(void)
{
    uint8_t reply[PAD_PROTO_MAX_DATA];
    pad_proto_pad_event_t ev;

    const uint8_t reset[] = { 0xF0, 0xD9 };
    ev = PAD_PROTO_PAD_EVENT_NONE;
    CHECK_EQ_INT(handle(reset, sizeof reset, 0, reply, &ev), 0);
    CHECK_EQ_INT(ev, PAD_PROTO_PAD_EVENT_RESET);

    const uint8_t reset_bad[] = { 0xF0, 0x00 };
    const uint8_t reset_bad_want[] = { 0x01, 0x02 };
    size_t n = handle(reset_bad, sizeof reset_bad, 0, reply, &ev);
    CHECK_BYTES(reply, n, reset_bad_want);
    CHECK_EQ_INT(ev, PAD_PROTO_PAD_EVENT_NONE);

    const uint8_t addr[] = { 0xF1, 0x01 };
    const uint8_t addr_want[] = { 0x01, 0x01 };
    n = handle(addr, sizeof addr, 0, reply, &ev);
    CHECK_BYTES(reply, n, addr_want);

    const uint8_t addr_bad[] = { 0xF1, 0x02 };
    const uint8_t addr_bad_want[] = { 0x01, 0x02 };
    n = handle(addr_bad, sizeof addr_bad, 0, reply, &ev);
    CHECK_BYTES(reply, n, addr_bad_want);

    const uint8_t id[] = { 0x10 };
    const uint8_t id_want[] = { 0x01, 0x01, 'C', 'Y', 'D', '-', 'P', 'A', 'D', ';', 'S', 'T', 'M',
                                '3', '2', 'C', '0', '1', '1', ';', 'v', '1', 0x00 };
    n = handle(id, sizeof id, 0, reply, &ev);
    CHECK_BYTES(reply, n, id_want);

    const uint8_t null_id_want[] = { 0x01, 0x01, 0x00 };
    n = pad_proto_pad_handle(id, 1, 0, NULL, reply, sizeof reply, NULL);
    CHECK_BYTES(reply, n, null_id_want);

    const uint8_t feat[] = { 0x14 };
    const uint8_t feat_want[] = { 0x01, 0x01, 0x01, 0x01, 0x0C, 0x00, 0x00 };
    n = handle(feat, sizeof feat, 0, reply, &ev);
    CHECK_BYTES(reply, n, feat_want);

    const uint8_t sw[] = { 0x20, 0x01, 0x02 };
    const uint8_t sw_want[] = { 0x01, 0x01, 0x00, 0x81, 0x10 };
    n = handle(sw, sizeof sw, GE_BTN_START | GE_BTN_B | GE_BTN_F, reply, &ev);
    CHECK_BYTES(reply, n, sw_want);

    const uint8_t sw_p2[] = { 0x20, 0x02, 0x02 };
    const uint8_t sw_b1[] = { 0x20, 0x01, 0x01 };
    const uint8_t param_err[] = { 0x01, 0x02 };
    n = handle(sw_p2, sizeof sw_p2, 0, reply, &ev);
    CHECK_BYTES(reply, n, param_err);
    n = handle(sw_b1, sizeof sw_b1, 0, reply, &ev);
    CHECK_BYTES(reply, n, param_err);

    const uint8_t unknown[] = { 0x11 };
    const uint8_t unknown_want[] = { 0x02 };
    n = handle(unknown, sizeof unknown, 0, reply, &ev);
    CHECK_BYTES(reply, n, unknown_want);
    /* unknown after a good command: still just STATUS 02 */
    const uint8_t unknown2[] = { 0x14, 0x30 };
    n = handle(unknown2, sizeof unknown2, 0, reply, &ev);
    CHECK_BYTES(reply, n, unknown_want);

    /* empty request: STATUS 01 only */
    const uint8_t status_only[] = { 0x01 };
    n = handle(NULL, 0, 0, reply, &ev);
    CHECK_BYTES(reply, n, status_only);
}

static void test_pad_truncated_params(void)
{
    uint8_t reply[PAD_PROTO_MAX_DATA];
    const uint8_t param_err[] = { 0x01, 0x02 };
    const uint8_t sw1[] = { 0x20 };
    const uint8_t sw2[] = { 0x20, 0x01 };
    const uint8_t f1[] = { 0xF1 };
    const uint8_t f0[] = { 0xF0 };
    pad_proto_pad_event_t ev;
    size_t n = handle(sw1, sizeof sw1, 0, reply, &ev);
    CHECK_BYTES(reply, n, param_err);
    n = handle(sw2, sizeof sw2, 0, reply, &ev);
    CHECK_BYTES(reply, n, param_err);
    n = handle(f1, sizeof f1, 0, reply, &ev);
    CHECK_BYTES(reply, n, param_err);
    n = handle(f0, sizeof f0, 0, reply, &ev);
    CHECK_BYTES(reply, n, param_err);
    CHECK_EQ_INT(ev, PAD_PROTO_PAD_EVENT_NONE);
    /* after a complete command */
    const uint8_t mixed[] = { 0xF1, 0x01, 0x20, 0x01 };
    const uint8_t mixed_want[] = { 0x01, 0x01, 0x02 };
    n = handle(mixed, sizeof mixed, 0, reply, &ev);
    CHECK_BYTES(reply, n, mixed_want);
}

static void test_pad_multiple_commands(void)
{
    uint8_t reply[PAD_PROTO_MAX_DATA];
    pad_proto_pad_event_t ev;
    const uint8_t req[] = { 0xF1, 0x01, 0x20, 0x01, 0x02, 0x14, 0x20, 0x02, 0x02 };
    const uint8_t want[] = { 0x01, 0x01, 0x01, 0x00, 0x22, 0x00, 0x01,
                             0x01, 0x01, 0x0C, 0x00, 0x00, 0x02 };
    size_t n = handle(req, sizeof req, GE_BTN_UP | GE_BTN_A, reply, &ev);
    CHECK_BYTES(reply, n, want);

    /* reset after other commands: no reply at all */
    const uint8_t with_reset[] = { 0x20, 0x01, 0x02, 0xF0, 0xD9, 0x14 };
    ev = PAD_PROTO_PAD_EVENT_NONE;
    CHECK_EQ_INT(handle(with_reset, sizeof with_reset, 0, reply, &ev), 0);
    CHECK_EQ_INT(ev, PAD_PROTO_PAD_EVENT_RESET);
    CHECK_EQ_INT(pad_proto_pad_handle(with_reset, sizeof with_reset, 0, "", reply, sizeof reply,
                                      NULL),
                 0);
}

static void test_pad_overflow(void)
{
    uint8_t reply[PAD_PROTO_MAX_DATA];
    const uint8_t sw[] = { 0x20, 0x01, 0x02 };
    const uint8_t overflow[] = { 0x04 };
    /* exactly fits */
    CHECK_EQ_INT(pad_proto_pad_handle(sw, sizeof sw, 0, "", reply, 5, NULL), 5);
    /* one short */
    size_t n = pad_proto_pad_handle(sw, sizeof sw, 0, "", reply, 4, NULL);
    CHECK_BYTES(reply, n, overflow);
    n = pad_proto_pad_handle(sw, sizeof sw, 0, "", reply, 1, NULL);
    CHECK_BYTES(reply, n, overflow);
    CHECK_EQ_INT(pad_proto_pad_handle(sw, sizeof sw, 0, "", reply, 0, NULL), 0);
    CHECK_EQ_INT(pad_proto_pad_handle(sw, sizeof sw, 0, "", NULL, 8, NULL), 0);

    /* ID of exactly PAD_PROTO_ID_MAX_LEN fits; one more overflows even with a big cap */
    char id[PAD_PROTO_ID_MAX_LEN + 2];
    memset(id, 'i', sizeof id);
    id[PAD_PROTO_ID_MAX_LEN] = '\0';
    const uint8_t req[] = { 0x10 };
    static uint8_t big[256];
    CHECK_EQ_INT(pad_proto_pad_handle(req, 1, 0, id, big, sizeof big, NULL), PAD_PROTO_MAX_DATA);
    char out[64];
    CHECK(pad_proto_parse_id_reply(big, PAD_PROTO_MAX_DATA, out, sizeof out));
    CHECK_EQ_INT(strlen(out), PAD_PROTO_ID_MAX_LEN);
    id[PAD_PROTO_ID_MAX_LEN] = 'i';
    id[PAD_PROTO_ID_MAX_LEN + 1] = '\0';
    n = pad_proto_pad_handle(req, 1, 0, id, big, sizeof big, NULL);
    CHECK_BYTES(big, n, overflow);

    /* too many commands in one request */
    uint8_t many[16];
    memset(many, 0x14, sizeof many);
    n = pad_proto_pad_handle(many, sizeof many, 0, "", big, sizeof big, NULL);
    CHECK_BYTES(big, n, overflow);
}

/* ---- Full loop ---- */

static uint32_t round_trip(uint32_t pad_buttons, int *ok)
{
    /* host: request */
    uint8_t req[PAD_PROTO_REQ_MAX];
    uint8_t wire[PAD_PROTO_MAX_PACKET];
    size_t n = pad_proto_encode(PAD_PROTO_ADDR_PAD, req, pad_proto_req_switch(req), wire,
                                sizeof wire);

    /* pad: decode, handle, encode reply */
    pad_proto_decoder_t pad_dec;
    pad_proto_decoder_reset(&pad_dec);
    uint8_t reply[PAD_PROTO_MAX_DATA];
    size_t reply_len = 0;
    int got = 0;
    for (size_t i = 0; i < n; i++) {
        if (pad_proto_decoder_feed(&pad_dec, wire[i]) == PAD_PROTO_FEED_PACKET &&
            pad_proto_pad_accepts(pad_dec.dst)) {
            reply_len = pad_proto_pad_handle(pad_dec.data, pad_dec.data_len, pad_buttons,
                                             "CYD-PAD;STM32C011;v1", reply, sizeof reply, NULL);
            ++got;
        }
    }
    *ok = got == 1 && reply_len > 0;
    n = pad_proto_encode(PAD_PROTO_ADDR_HOST, reply, reply_len, wire, sizeof wire);

    /* host: decode, parse */
    pad_proto_decoder_t host_dec;
    pad_proto_decoder_reset(&host_dec);
    uint32_t buttons = 0xDEADu;
    got = 0;
    for (size_t i = 0; i < n; i++) {
        if (pad_proto_decoder_feed(&host_dec, wire[i]) == PAD_PROTO_FEED_PACKET) {
            ++got;
            if (host_dec.dst != PAD_PROTO_ADDR_HOST ||
                !pad_proto_parse_switch_reply(host_dec.data, host_dec.data_len, &buttons)) {
                *ok = 0;
            }
        }
    }
    if (got != 1) {
        *ok = 0;
    }
    return buttons;
}

static void test_full_loop(void)
{
    /* every 12-bit mask; several of them make E0 / D0 in the reply or SUM */
    for (uint32_t m = 0; m <= PAD_PROTO_BUTTON_MASK; m++) {
        int ok = 0;
        const uint32_t got = round_trip(m, &ok);
        if (!ok || got != m) {
            CHECK(ok);
            CHECK_EQ_INT(got, m);
            break;
        }
    }
    /* bits outside the mask are not sent */
    int ok = 0;
    CHECK_EQ_INT(round_trip(0xFFFFFFFFu, &ok), PAD_PROTO_BUTTON_MASK);
    CHECK(ok);
}

int main(void)
{
    RUN(test_doc_example_request);
    RUN(test_doc_example_reply);
    RUN(test_escape_data);
    RUN(test_escape_dst_len_sum);
    RUN(test_escape_roundtrip_all_values);
    RUN(test_encode_limits);
    RUN(test_decoder_sum_error);
    RUN(test_decoder_overflow_and_format);
    RUN(test_decoder_resync);
    RUN(test_decoder_back_to_back);
    RUN(test_button_map);
    RUN(test_requests);
    RUN(test_parse_switch_reply);
    RUN(test_parse_id_reply);
    RUN(test_parse_features_reply);
    RUN(test_pad_commands);
    RUN(test_pad_truncated_params);
    RUN(test_pad_multiple_commands);
    RUN(test_pad_overflow);
    RUN(test_full_loop);
    return g_failures == 0 ? 0 : 1;
}
