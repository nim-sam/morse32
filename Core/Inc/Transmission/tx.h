#ifndef TX_H
#define TX_H

#include "common.h"
#include <stdint.h>

// Intervals between different transmitted morse signals
#ifndef TX_PERIOD_MS
#define TX_PERIOD_MS 100U
#endif

// Put the TX Trig pin in its idle (low) state
// To be called after rx_init()
void tx_init(void);

// Fire one 40 kHz burst right now (one Trig pulse)
void tx_send_pulse(void);

// Sends two consecutive pulses with a period width of <width>
void tx_send_pulse_pair(US_SYMBOL_PERIOD_WIDTH width);

// Encodes and sends symbol via period width between two consecutive
// trig pulses
void tx_send_symbol(US_SYMBOL symbol);

/* Non-blocking: call every main-loop iteration. Sends a pulse every
 * TX_PERIOD_MS. */
// void tx_task(void);

#endif /* TX_H */
