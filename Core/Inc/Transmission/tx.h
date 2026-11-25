#ifndef TX_H
#define TX_H

#include "common.h"
#include <stdint.h>

/* Gap that breaks the chain. Longer than the largest accepted symbol gap, so
 * the receiver treats the next pulse as a fresh start instead of a symbol. */
#ifndef TX_CHAIN_BREAK_MS
#define TX_CHAIN_BREAK_MS (SPACE_WIDTH + US_SYMBOL_TOLERANCE + 30U)
#endif
_Static_assert(TX_CHAIN_BREAK_MS > TX_BUSY_MS, "chain break shorter than TX busy window");

/* tx_send_symbol() must be called at least this long before the symbol's
 * end pulse is due, or the chain is broken and restarted (a timing
 * violation, counted by tx_violation_count()). */
#ifndef TX_LATE_MARGIN_US
#define TX_LATE_MARGIN_US 500U
#endif

// Put the TX Trig pin in its idle (low) state
// To be called after rx_init()
void tx_init(void);

// Fire one 40 kHz burst right now (one Trig pulse)
void tx_send_pulse(void);

/* Sends one symbol as the period since the previous pulse. If the chain is
 * idle (or the call came too late to keep it), a start pulse is sent first.
 * Blocks while servicing RX until the symbol's end pulse has fired, and
 * returns that pulse's timestamp (now_us() units).
 * For the maximum rate, call it again right after it returns: anything
 * done in between must take less than DOT_WIDTH. */
uint32_t tx_send_symbol(US_SYMBOL symbol);

/* Number of times a call came too late and the chain had to restart. */
uint32_t tx_violation_count(void);

/* Called repeatedly while tx_send_symbol() waits for a pulse deadline, with
 * the time left. The default (weak) version does nothing, so the wait is a
 * pure busy-wait. Under an RTOS, override it to sleep while remaining_us is
 * large, so other tasks can run, and return without sleeping near the
 * deadline so the pulse stays exact. RX edge timestamps come from the TIM2
 * interrupt, so sleeping does not change measured widths. */
void tx_wait_hook(uint32_t remaining_us);

#endif /* TX_H */
