/* cyd_buttons_i2c_logic: decode for each expander chip, init/read descriptors. */
#include <stdint.h>
#include "cyd_buttons_i2c_logic.h"
#include "test_support.h"

#define PCF CYD_BUTTONS_I2C_CHIP_PCF8574
#define TCA CYD_BUTTONS_I2C_CHIP_TCA9555
#define MCP CYD_BUTTONS_I2C_CHIP_MCP23017

static void test_all_released(void)
{
    const uint8_t one[1] = { 0xFF };
    const uint8_t two[2] = { 0xFF, 0xFF };
    CHECK_EQ_INT(cyd_buttons_i2c_decode(PCF, one), 0);
    CHECK_EQ_INT(cyd_buttons_i2c_decode(TCA, two), 0);
    CHECK_EQ_INT(cyd_buttons_i2c_decode(MCP, two), 0);
}

static void test_single_buttons(void)
{
    for (int bit = 0; bit < 12; bit++) {
        uint16_t raw = (uint16_t)(0xFFFFu & ~(1u << bit));
        const uint8_t two[2] = { (uint8_t)(raw & 0xFF), (uint8_t)(raw >> 8) };
        CHECK_EQ_INT(cyd_buttons_i2c_decode(TCA, two), 1u << bit);
        CHECK_EQ_INT(cyd_buttons_i2c_decode(MCP, two), 1u << bit);
        if (bit < 8) {
            const uint8_t one[1] = { two[0] };
            CHECK_EQ_INT(cyd_buttons_i2c_decode(PCF, one), 1u << bit);
        }
    }
}

static void test_port1_and_ignored_bits(void)
{
    /* port 0 = A pressed (bit 4), port 1 = SELECT (bit 11) and ignored bits 12..15 low */
    const uint8_t two[2] = { 0xEF, 0x07 };
    CHECK_EQ_INT(cyd_buttons_i2c_decode(TCA, two), (1u << 4) | (1u << 11));
    CHECK_EQ_INT(cyd_buttons_i2c_decode(MCP, two), (1u << 4) | (1u << 11));
    const uint8_t all[2] = { 0x00, 0x00 };
    CHECK_EQ_INT(cyd_buttons_i2c_decode(TCA, all), CYD_BUTTONS_I2C_MASK);
}

static void test_pcf8574_never_sets_upper_bits(void)
{
    for (int v = 0; v < 256; v++) {
        const uint8_t one[1] = { (uint8_t)v };
        const uint32_t m = cyd_buttons_i2c_decode(PCF, one);
        CHECK_EQ_INT(m & ~0xFFu, 0);
        CHECK_EQ_INT(m, (~(unsigned)v) & 0xFFu);
    }
    /* a stray second byte must be ignored */
    const uint8_t extra[2] = { 0xFF, 0x00 };
    CHECK_EQ_INT(cyd_buttons_i2c_decode(PCF, extra), 0);
}

static void test_descriptors(void)
{
    const cyd_buttons_i2c_desc_t *d = cyd_buttons_i2c_desc(PCF);
    CHECK(d != NULL);
    CHECK_EQ_INT(d->init_count, 1);
    CHECK(!d->init[0].has_reg);
    CHECK_EQ_INT(d->init[0].value, 0xFF);
    CHECK(!d->read_has_reg);
    CHECK_EQ_INT(d->read_len, 1);

    d = cyd_buttons_i2c_desc(TCA);
    CHECK_EQ_INT(d->init_count, 4);
    CHECK_EQ_INT(d->init[0].reg, 0x06);
    CHECK_EQ_INT(d->init[0].value, 0xFF);
    CHECK_EQ_INT(d->init[1].reg, 0x07);
    CHECK_EQ_INT(d->init[1].value, 0xFF);
    CHECK_EQ_INT(d->init[2].reg, 0x04);
    CHECK_EQ_INT(d->init[2].value, 0x00);
    CHECK_EQ_INT(d->init[3].reg, 0x05);
    CHECK_EQ_INT(d->init[3].value, 0x00);
    CHECK(d->read_has_reg);
    CHECK_EQ_INT(d->read_reg, 0x00);
    CHECK_EQ_INT(d->read_len, 2);

    d = cyd_buttons_i2c_desc(MCP);
    CHECK_EQ_INT(d->init_count, 6);
    static const uint8_t regs[6] = { 0x00, 0x01, 0x02, 0x03, 0x0C, 0x0D };
    static const uint8_t vals[6] = { 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF };
    for (int i = 0; i < 6; i++) {
        CHECK(d->init[i].has_reg);
        CHECK_EQ_INT(d->init[i].reg, regs[i]);
        CHECK_EQ_INT(d->init[i].value, vals[i]);
    }
    CHECK(d->read_has_reg);
    CHECK_EQ_INT(d->read_reg, 0x12);
    CHECK_EQ_INT(d->read_len, 2);
    CHECK(d->read_len <= CYD_BUTTONS_I2C_MAX_READ);

    CHECK(cyd_buttons_i2c_desc((cyd_buttons_i2c_chip_t)99) == NULL);
}

int main(void)
{
    RUN(test_all_released);
    RUN(test_single_buttons);
    RUN(test_port1_and_ignored_bits);
    RUN(test_pcf8574_never_sets_upper_bits);
    RUN(test_descriptors);
    return g_failures == 0 ? 0 : 1;
}
