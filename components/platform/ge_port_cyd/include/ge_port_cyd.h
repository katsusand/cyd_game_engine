#pragma once

/*
 * ge_port_cyd: ge_platform_t for the CYD board.
 *
 * Clock: esp_timer. LCD: cyd_lcd with two DMA strip buffers.
 * Input: BOOT button (GE_BTN_START) | I2C expander buttons (cyd_buttons_i2c),
 * and the XPT2046 touch, mapped through the saved or default calibration.
 * Calibration lives in NVS namespace "ge_input", key "touch_cal" (uint16_t[8]).
 * Details: docs/ge_input.md.
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "ge_core.h"
#include "ge_touch_map.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Initialises the LCD, BOOT button, I2C buttons and touch, and fills
 * *platform and the strips. NVS must already be initialised (nvs_flash_init);
 * without it the saved calibration is not found and the default range is used.
 */
esp_err_t ge_port_cyd_init(ge_platform_t *platform, ge_pixel_t **strip_a, ge_pixel_t **strip_b);

/* Touch geometry built from Kconfig; valid after ge_port_cyd_init(), lives for the whole run. */
const ge_touch_geom_t *ge_port_cyd_touch_geom(void);

/*
 * True when the touch calibration scene should run before the game: touch is
 * enabled and there is no valid saved calibration, or BOOT was held for 200 ms
 * inside the 1 s boot window that ge_port_cyd_init() opens (a hint is shown on
 * the LCD; the window is skipped when touch is not ready). Press BOOT after
 * reset: BOOT low at reset enters download mode.
 * Cleared by a successful save.
 */
bool ge_port_cyd_touch_cal_needed(void);

/*
 * Writes the 8 raw values to NVS (and commits), then applies them to the
 * running touch map. Errors are logged; a failed write still applies the
 * calibration until reboot. Signature matches ge_touch_cal_config_t.save.
 */
void ge_port_cyd_touch_cal_save(void *ctx, const uint16_t params[TOUCH_CAL_PARAM_COUNT]);

#ifdef __cplusplus
}
#endif
