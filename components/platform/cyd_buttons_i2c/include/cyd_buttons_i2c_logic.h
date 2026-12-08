#pragma once

/*
 * Pure-C logic for the I2C GPIO-expander buttons: init sequences, read
 * descriptors and decoding. No ESP-IDF headers, so it is host-testable.
 *
 * Default button map: expander bit n (0..11) -> mask bit n:
 *   0 UP, 1 DOWN, 2 LEFT, 3 RIGHT, 4 A, 5 B, 6 C, 7 D, 8 E, 9 F, 10 START, 11 SELECT
 * This is identical to the engine's GE_BTN_* values (ge_core.h: UP = 1<<0 ...
 * SELECT = 1<<11); ge_core.h is deliberately not included here. Bits 12..15
 * are ignored. Buttons are active low (pressed = 0).
 */

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CYD_BUTTONS_I2C_CHIP_PCF8574 = 0,
    CYD_BUTTONS_I2C_CHIP_TCA9555,
    CYD_BUTTONS_I2C_CHIP_MCP23017,
} cyd_buttons_i2c_chip_t;

#define CYD_BUTTONS_I2C_MASK 0x0FFFu /* bits 0..11 */
#define CYD_BUTTONS_I2C_MAX_READ 2

/* One write transaction: [reg, value], or just [value] when has_reg is false. */
typedef struct {
    bool has_reg;
    uint8_t reg;
    uint8_t value;
} cyd_buttons_i2c_write_t;

typedef struct {
    const cyd_buttons_i2c_write_t *init;
    size_t init_count;
    bool read_has_reg; /* false: plain read without a register pointer write */
    uint8_t read_reg;  /* start register (when read_has_reg) */
    size_t read_len;   /* bytes to read, 1..CYD_BUTTONS_I2C_MAX_READ */
} cyd_buttons_i2c_desc_t;

/* Never NULL for a valid chip; NULL for an unknown value. */
const cyd_buttons_i2c_desc_t *cyd_buttons_i2c_desc(cyd_buttons_i2c_chip_t chip);

/* bytes: read_len raw bytes (byte 0 = port/GPIO A = bits 0..7, byte 1 = port B = bits 8..15). */
uint32_t cyd_buttons_i2c_decode(cyd_buttons_i2c_chip_t chip, const uint8_t *bytes);
