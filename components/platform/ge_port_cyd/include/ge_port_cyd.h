#pragma once

/*
 * ge_port_cyd: ge_platform_t for the CYD board.
 *
 * Clock: esp_timer. LCD: cyd_lcd with two DMA strip buffers.
 * Input (M1): BOOT button -> GE_BTN_START. Touch and external buttons come
 * with ge_input in M2.
 */

#include "esp_err.h"
#include "ge_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialises the LCD and BOOT button and fills *platform and the strips. */
esp_err_t ge_port_cyd_init(ge_platform_t *platform, ge_pixel_t **strip_a, ge_pixel_t **strip_b);

#ifdef __cplusplus
}
#endif
