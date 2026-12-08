#pragma once

/*
 * UART pad (STM32C011, JVS-like protocol over 3.3 V UART), CYD side.
 * Enabled with Kconfig "CYD UART pad" (docs/uart_pad.md).
 *
 * An input task on core 0 polls the pad every CYD_PAD_UART_POLL_MS and keeps
 * the button state; the game task only reads that state, never waits on the
 * UART. Button bits are GE_BTN_* (see pad_proto.h).
 *
 * Shares the default GPIOs 27/22 with the I2C buttons: enabling both on the
 * same pins is a build error.
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Disabled: does nothing, returns ESP_OK. Enabled: installs the UART driver
 * and starts the input task, which looks for the pad itself (the app start is
 * not held up). If the driver or the task cannot be set up, logs a warning,
 * stays disabled and still returns ESP_OK (the game runs without the pad). */
esp_err_t cyd_pad_uart_init(void);

/* Call every game tick from the game task. Returns held | pressed since the
 * last call (a tap shorter than a tick is seen once). 0 when disabled or
 * disconnected. Never blocks. */
uint32_t cyd_pad_uart_read(void);

bool cyd_pad_uart_connected(void);

/* Failed switch reads so far: timeouts + SUM errors + bad STATUS/REPORT +
 * malformed replies. */
uint32_t cyd_pad_uart_error_count(void);

#ifdef __cplusplus
}
#endif
