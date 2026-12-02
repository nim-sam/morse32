#ifndef TX_H
#define TX_H

#include "Transmission/common.h"
#include <stdbool.h>

// Gap longer than any symbol, used to restart the pulse chain
#define TX_CHAIN_BREAK_MS  (SPACE_PERIOD_MS + SYMBOL_TOLERANCE_MS + 30U)
// A symbol has to be sent at least this long before the next pulse is due
#define TX_LATE_MARGIN_US  500U
// While waiting for a pulse, sleep if more than this is left, otherwise busy-wait
#define TX_SLEEP_GUARD_US  3000U

extern volatile bool tx_running;  // set by tx_init()
extern volatile uint32_t tx_last_pulse_us;

void tx_init(void);                   // creates tx_task
void tx_send(morse_symbol_t symbol);  // adds a symbol to the send buffer

#endif
