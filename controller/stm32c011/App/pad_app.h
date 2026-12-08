#ifndef PAD_APP_H
#define PAD_APP_H

/*
 * UART pad application (docs/uart_pad.md "Controller Firmware").
 * Called only from USER CODE blocks of the CubeMX-generated main.c and
 * stm32c0xx_it.c, so the project can be regenerated without losing it.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Counters for the debugger (read-only outside pad_app.c). */
typedef struct {
    uint32_t requests;     /* valid packets addressed to the pad */
    uint32_t replies;      /* packets sent */
    uint32_t uart_errors;  /* ORE / FE / NE seen; the packet in progress is dropped */
    uint32_t sum_errors;   /* decoder ERR_SUM, any DST (STATUS 03 only to 0x01 / 0xFF) */
    uint32_t overflows;    /* decoder ERR_OVERFLOW, any DST (STATUS 04 only to 0x01 / 0xFF) */
    uint32_t format_errors;/* decoder ERR_FORMAT (LEN 0), ignored */
    uint32_t dropped;      /* request or error reply lost because one was still pending */
} pad_app_stats_t;

extern volatile pad_app_stats_t pad_app_stats;

/* main.c USER CODE 2: after MX_*_Init(). Enables the SysTick and USART1 RX interrupts. */
void pad_app_init(void);

/* main.c USER CODE 3 (inside while (1)): handles a pending request, then sleeps until an interrupt. */
void pad_app_poll(void);

/* stm32c0xx_it.c SysTick_Handler USER CODE: button scan + debounce + status LED. */
void pad_app_tick_1ms(void);

/* stm32c0xx_it.c USART1_IRQHandler USER CODE: one received byte into the decoder. */
void pad_app_usart1_irq(void);

#ifdef __cplusplus
}
#endif

#endif /* PAD_APP_H */
