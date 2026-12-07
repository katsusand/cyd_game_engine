#pragma once

/*
 * External buttons through an I2C GPIO expander (PCF8574 / TCA9555 / MCP23017,
 * chosen in Kconfig "CYD I2C buttons"). Buttons switch to GND (active low).
 * Button bit layout: see cyd_buttons_i2c_logic.h (identical to GE_BTN_*).
 *
 * Bus pull-ups: external 4.7k pull-ups on SDA/SCL are expected (most modules
 * have them). The internal pull-ups are enabled only as a fallback.
 * The expander INT pin (GPIO35) is not used: polling every tick is enough.
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Off: does nothing, returns ESP_OK. If the device does not answer, logs a
 * warning, stays disabled and still returns ESP_OK (the game runs without it). */
esp_err_t cyd_buttons_i2c_init(void);

/* Call every game tick from the game task. Returns the button mask, 0 when
 * disabled or on a read error (short timeout, never stalls a frame). */
uint32_t cyd_buttons_i2c_read(void);

bool cyd_buttons_i2c_active(void);
uint32_t cyd_buttons_i2c_error_count(void);

#ifdef __cplusplus
}
#endif
