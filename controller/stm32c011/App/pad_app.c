/*
 * UART pad application for the STM32C011F4P6 (docs/uart_pad.md).
 *
 * Contexts:
 *   SysTick (1 ms, NVIC prio 3): scan 12 buttons, eager debounce.
 *   USART1 RX (NVIC prio 0):     bytes -> pad_proto decoder -> pending request.
 *   main loop:                   pending request -> pad_proto_pad_handle ->
 *                                encode -> polled TX, otherwise __WFI.
 *
 * The link is 4-wire full-duplex RS-485: the pad drives the shared up pair
 * only while it sends. USART1 drives the transceiver's DE on PB6 by itself
 * (DE mode, set up by CubeMX in MX_USART1_UART_Init), so the code here never
 * touches DE.
 *
 * Shared state is single-writer: s_buttons is written only by SysTick,
 * the pending request only by USART1 while s_req_pending == 0 and only by
 * the main loop (clearing the flag) while it is 1.
 */

#include "pad_app.h"

#include <stdbool.h>
#include <string.h>

#include "main.h"
#include "pad_proto.h"

#define PAD_APP_ID "CYD-PAD;STM32C011;v1"

/* Eager debounce: after an accepted edge, ignore that pin for this many ticks. */
#define DEBOUNCE_LOCKOUT_MS 5u

/* ---- Buttons ---- */

typedef struct {
    GPIO_TypeDef *port;
    uint32_t pin;
} button_pin_t;

/* Index = GE_BTN bit (pad_proto.h): UP DOWN LEFT RIGHT A B C D E F START SELECT. */
static const button_pin_t k_buttons[PAD_PROTO_BUTTONS] = {
    { button_up_GPIO_Port, button_up_Pin },
    { button_down_GPIO_Port, button_down_Pin },
    { button_left_GPIO_Port, button_left_Pin },
    { button_right_GPIO_Port, button_right_Pin },
    { button_A_GPIO_Port, button_A_Pin },
    { button_B_GPIO_Port, button_B_Pin },
    { button_C_GPIO_Port, button_C_Pin },
    { button_D_GPIO_Port, button_D_Pin },
    { button_E_GPIO_Port, button_E_Pin },
    { button_F_GPIO_Port, button_F_Pin },
    { button_start_GPIO_Port, button_start_Pin },
    { button_select_GPIO_Port, button_select_Pin },
};

static volatile uint32_t s_buttons; /* debounced GE_BTN mask; written by SysTick only */
static uint8_t s_lockout[PAD_PROTO_BUTTONS];

/* ---- Receive (USART1 ISR) -> main loop ---- */

static pad_proto_decoder_t s_dec; /* USART1 ISR only */
static volatile uint8_t s_req_pending;
static uint8_t s_req_status; /* 0: s_req_data is a request; else 1-byte STATUS reply */
static uint8_t s_req_len;
static uint8_t s_req_data[PAD_PROTO_MAX_DATA];

volatile pad_app_stats_t pad_app_stats;

void pad_app_init(void)
{
    pad_proto_decoder_reset(&s_dec);

    /* Start RX clean: drop a byte or error latched during init. */
    LL_USART_ClearFlag_ORE(USART1);
    LL_USART_ClearFlag_FE(USART1);
    LL_USART_ClearFlag_NE(USART1);
    if (LL_USART_IsActiveFlag_RXNE_RXFNE(USART1)) {
        (void)LL_USART_ReceiveData8(USART1);
    }
    /* CubeMX enables USART1_IRQn in the NVIC but no USART interrupt source. */
    LL_USART_EnableIT_RXNE_RXFNE(USART1);

    /* LL_Init1msTick() starts SysTick without TICKINT; turn the 1 ms IRQ on. */
    LL_SYSTICK_EnableIT();
}

/* ---- SysTick ---- */

static uint32_t read_buttons_raw(void)
{
    /* One read per port, so a scan is one snapshot. START is on PC15. */
    const uint32_t a = LL_GPIO_ReadInputPort(GPIOA);
    const uint32_t b = LL_GPIO_ReadInputPort(GPIOB);
    const uint32_t c = LL_GPIO_ReadInputPort(GPIOC);
    uint32_t pressed = 0;
    for (unsigned i = 0; i < PAD_PROTO_BUTTONS; i++) {
        const button_pin_t *p = &k_buttons[i];
        const uint32_t level = p->port == GPIOA   ? a
                               : p->port == GPIOB ? b
                               : p->port == GPIOC ? c
                                                  : LL_GPIO_ReadInputPort(p->port);
        if ((level & p->pin) == 0u) { /* active low */
            pressed |= 1u << i;
        }
    }
    return pressed;
}

static void debounce_tick(void)
{
    const uint32_t raw = read_buttons_raw();
    uint32_t state = s_buttons;
    const uint32_t diff = raw ^ state;
    for (unsigned i = 0; i < PAD_PROTO_BUTTONS; i++) {
        if (s_lockout[i] != 0u) {
            s_lockout[i]--;
        } else if (diff & (1u << i)) {
            state ^= 1u << i;
            s_lockout[i] = DEBOUNCE_LOCKOUT_MS;
        }
    }
    s_buttons = state;
}

void pad_app_tick_1ms(void)
{
    debounce_tick();
}

/* ---- USART1 RX ---- */

/* ISR: hand a request (status 0) or a 1-byte STATUS reply to the main loop. */
static void queue_request(const uint8_t *data, uint8_t len, uint8_t status)
{
    if (s_req_pending) {
        pad_app_stats.dropped++;
        return;
    }
    if (len != 0u) {
        memcpy(s_req_data, data, len);
    }
    s_req_len = len;
    s_req_status = status;
    s_req_pending = 1;
}

void pad_app_usart1_irq(void)
{
    const uint32_t isr = LL_USART_ReadReg(USART1, ISR);
    const bool error = (isr & (LL_USART_ISR_ORE | LL_USART_ISR_FE | LL_USART_ISR_NE)) != 0u;
    if (error) {
        /* ORE left set stops reception; FE/NE mark a bad byte. Clear them all. */
        LL_USART_WriteReg(USART1, ICR, LL_USART_ICR_ORECF | LL_USART_ICR_FECF | LL_USART_ICR_NECF);
        pad_app_stats.uart_errors++;
        /* A byte is missing or corrupt: drop the packet in progress. */
        pad_proto_decoder_reset(&s_dec);
    }
    if ((isr & LL_USART_ISR_RXNE_RXFNE) == 0u) {
        return;
    }
    const uint8_t byte = LL_USART_ReceiveData8(USART1);
    if (error) {
        return; /* the byte that came with FE/NE (or ahead of a lost one) is not trusted */
    }

    switch (pad_proto_decoder_feed(&s_dec, byte)) {
    case PAD_PROTO_FEED_PACKET:
        if (pad_proto_pad_accepts(s_dec.dst)) {
            pad_app_stats.requests++;
            queue_request(s_dec.data, s_dec.data_len, 0);
        }
        break;
    /* Broken packets are counted whatever their DST, but answered (1-byte
     * STATUS 03 / 04) only when DST is ours or broadcast: the line also
     * carries packets for other nodes (e.g. the synth at 0x10), and the CYD
     * must not get replies it did not ask the pad for. The decoder has
     * parsed DST before it can report either error. */
    case PAD_PROTO_FEED_ERR_SUM:
        pad_app_stats.sum_errors++;
        if (pad_proto_pad_accepts(s_dec.dst)) {
            queue_request(NULL, 0, PAD_PROTO_STATUS_SUM_ERROR);
        }
        break;
    case PAD_PROTO_FEED_ERR_OVERFLOW:
        pad_app_stats.overflows++;
        if (pad_proto_pad_accepts(s_dec.dst)) {
            queue_request(NULL, 0, PAD_PROTO_STATUS_OVERFLOW);
        }
        break;
    case PAD_PROTO_FEED_ERR_FORMAT:
        pad_app_stats.format_errors++;
        break;
    default:
        break;
    }
}

/* ---- Main loop ---- */

static void uart_send(const uint8_t *data, size_t len)
{
    /* Polled: at most PAD_PROTO_MAX_PACKET (71) bytes = 6.2 ms, usually 9 bytes.
     * No need to wait for TC: in DE mode USART1 raises DE before the first
     * start bit and drops it after the last stop bit (plus DEDT) by itself,
     * and the receiver is on the other pair (full duplex). */
    for (size_t i = 0; i < len; i++) {
        while (!LL_USART_IsActiveFlag_TXE_TXFNF(USART1)) {
        }
        LL_USART_TransmitData8(USART1, data[i]);
    }
}

void pad_app_poll(void)
{
    /* Sleep with PRIMASK set so a request that arrives between the check and
     * WFI still wakes the core (the ISR then runs after __enable_irq). */
    __disable_irq();
    if (!s_req_pending) {
        __WFI();
        __enable_irq();
        return;
    }
    __enable_irq(); /* also a compiler barrier: s_req_* are read after the flag */

    uint8_t req[PAD_PROTO_MAX_DATA];
    const uint8_t len = s_req_len;
    const uint8_t status = s_req_status;
    memcpy(req, s_req_data, len);
    __COMPILER_BARRIER();
    s_req_pending = 0; /* the ISR may queue the next request while we reply */

    uint8_t reply[PAD_PROTO_MAX_DATA];
    size_t n;
    pad_proto_pad_event_t ev = PAD_PROTO_PAD_EVENT_NONE;
    if (status != 0u) {
        reply[0] = status;
        n = 1;
    } else {
        n = pad_proto_pad_handle(req, len, s_buttons, PAD_APP_ID, reply, sizeof reply, &ev);
    }

    if (ev == PAD_PROTO_PAD_EVENT_RESET) {
        /* "Reset the receive state": nothing to do. The decoder is back in
         * "wait for SYNC" after every complete packet, and the reset request
         * itself was the pending one. Resetting the decoder here could drop
         * the next packet (e.g. the second F0 D9) if its bytes already arrived. */
        return;
    }
    if (n == 0u) {
        return;
    }

    uint8_t tx[PAD_PROTO_MAX_PACKET];
    const size_t m = pad_proto_encode(PAD_PROTO_ADDR_HOST, reply, n, tx, sizeof tx);
    if (m != 0u) {
        uart_send(tx, m);
        pad_app_stats.replies++;
    }
}
