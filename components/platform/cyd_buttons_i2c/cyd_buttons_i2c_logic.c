#include "cyd_buttons_i2c_logic.h"

/* PCF8574: quasi-bidirectional. Writing 0xFF releases all pins (weak pull-up
 * inputs). Read = one byte, no register. */
static const cyd_buttons_i2c_write_t k_pcf_init[] = {
    { false, 0x00, 0xFF },
};

/* TCA9555: 0x00/0x01 input ports, 0x04/0x05 polarity, 0x06/0x07 config
 * (1 = input). Has internal ~100k pull-ups on inputs. */
static const cyd_buttons_i2c_write_t k_tca_init[] = {
    { true, 0x06, 0xFF },
    { true, 0x07, 0xFF },
    { true, 0x04, 0x00 },
    { true, 0x05, 0x00 },
};

/* MCP23017 with IOCON.BANK = 0 (power-on default): IODIRA/B 0x00/0x01,
 * IPOLA/B 0x02/0x03, GPPUA/B 0x0C/0x0D, GPIOA/B 0x12/0x13. */
static const cyd_buttons_i2c_write_t k_mcp_init[] = {
    { true, 0x00, 0xFF },
    { true, 0x01, 0xFF },
    { true, 0x02, 0x00 },
    { true, 0x03, 0x00 },
    { true, 0x0C, 0xFF },
    { true, 0x0D, 0xFF },
};

static const cyd_buttons_i2c_desc_t k_desc[] = {
    [CYD_BUTTONS_I2C_CHIP_PCF8574] = {
        k_pcf_init, sizeof k_pcf_init / sizeof k_pcf_init[0], false, 0x00, 1 },
    [CYD_BUTTONS_I2C_CHIP_TCA9555] = {
        k_tca_init, sizeof k_tca_init / sizeof k_tca_init[0], true, 0x00, 2 },
    [CYD_BUTTONS_I2C_CHIP_MCP23017] = {
        k_mcp_init, sizeof k_mcp_init / sizeof k_mcp_init[0], true, 0x12, 2 },
};

const cyd_buttons_i2c_desc_t *cyd_buttons_i2c_desc(cyd_buttons_i2c_chip_t chip)
{
    if ((unsigned)chip >= sizeof k_desc / sizeof k_desc[0]) {
        return 0;
    }
    return &k_desc[chip];
}

uint32_t cyd_buttons_i2c_decode(cyd_buttons_i2c_chip_t chip, const uint8_t *bytes)
{
    const cyd_buttons_i2c_desc_t *d = cyd_buttons_i2c_desc(chip);
    if (!d || !bytes) {
        return 0;
    }
    uint32_t raw = bytes[0];
    if (d->read_len >= 2) {
        raw |= (uint32_t)bytes[1] << 8;
    }
    /* Active low: pressed = 0. Bits the chip does not have read as "released"
     * (never set), so PCF8574 can only ever produce bits 0..7. */
    uint32_t valid = (d->read_len >= 2) ? 0xFFFFu : 0x00FFu;
    return (~raw) & valid & CYD_BUTTONS_I2C_MASK;
}
