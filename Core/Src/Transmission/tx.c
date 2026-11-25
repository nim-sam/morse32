#include "Transmission/tx.h"
#include "Transmission/common.h"
#include "Transmission/rx.h"
#include <stdbool.h>

static uint32_t s_last_trig_us;
static bool     s_have_last;
static uint32_t s_violations;

void tx_init(void) {
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_RESET);
    s_have_last = false;
    s_violations = 0;
}

/* Fire one Trig pulse and record when it happened. Returns the timestamp. */
static uint32_t fire(void)
{
    uint32_t t = now_us();
    g_last_tx_trig_us = t;
    g_tx_trig_count++;
    s_last_trig_us = t;
    s_have_last = true;
    trig_pulse(TX_TRIG_GPIO_Port, TX_TRIG_Pin);
    return t;
}

void tx_send_pulse(void) {
    (void)fire();
}

/* Default wait hook: do nothing (bare-metal busy-wait). An RTOS build
 * overrides it to sleep while plenty of time is left; see tx.h. */
__attribute__((weak)) void tx_wait_hook(uint32_t remaining_us)
{
    (void)remaining_us;
}

/* Wait until now_us() reaches target while keeping the RX side serviced.
 * rx_listening_task() must NOT print or block here, or the pulse slips.
 * Only use for targets less than ~35 min ahead. */
static void wait_until_us(uint32_t target)
{
    int32_t remaining;
    while ((remaining = (int32_t)(target - now_us())) > 0) {
        rx_listening_task();
        tx_wait_hook((uint32_t)remaining);
    }
}

static uint32_t width_ms(US_SYMBOL symbol)
{
    switch (symbol) {
        case DOT:       return DOT_WIDTH;
        case DASH:      return DASH_WIDTH;
        case NEXT_CHAR: return NEXT_CHAR_WIDTH;
        case SPACE:     return SPACE_WIDTH;
        default:        return 0;
    }
}

uint32_t tx_send_symbol(US_SYMBOL symbol) {
    uint32_t w_us = width_ms(symbol) * 1000U;
    if (w_us == 0) return s_last_trig_us;

    /* Unsigned elapsed time is safe across the TIM2 wrap. */
    uint32_t elapsed = s_have_last ? (now_us() - s_last_trig_us) : UINT32_MAX;
    uint32_t break_us = TX_CHAIN_BREAK_MS * 1000U;

    if (elapsed > w_us - TX_LATE_MARGIN_US) {
        /* Can't continue the chain on time. */
        if (elapsed < break_us) {
            /* Called too late: the period already exceeds this symbol.
             * Let the gap grow past the break length so RX resyncs
             * instead of decoding a wrong symbol, then restart. */
            s_violations++;
            wait_until_us(s_last_trig_us + break_us);
        }
        (void)fire();                       /* start pulse */
    }

    wait_until_us(s_last_trig_us + w_us);   /* start-to-start = width */
    return fire();                          /* end pulse = next symbol's start */
}

uint32_t tx_violation_count(void)
{
    return s_violations;
}
