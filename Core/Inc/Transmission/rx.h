#ifndef RX_H
#define RX_H

#include "common.h"
#include <stdint.h>
#include <stdbool.h>

/* An Echo pulse shorter than this means a burst was heard. The HC-SR04 runs
 * Echo to its own timeout (commonly ~38 ms) when it hears nothing; measure
 * yours and adjust. */
#ifndef RX_NO_ECHO_THRESHOLD_US
#define RX_NO_ECHO_THRESHOLD_US 30000U
#endif

/* Minimum quiet time after Echo falls before re-triggering the module. */
#ifndef RX_RETRIGGER_GUARD_US
#define RX_RETRIGGER_GUARD_US 1000U
#endif

/* If Echo never completes within this time, abandon the window and retry. */
#ifndef RX_STALL_TIMEOUT_MS
#define RX_STALL_TIMEOUT_MS 400U
#endif

/* Starts TIM2 input capture on Echo. Call before tx_init(). */
void rx_init(void);

// Actively listens for incoming TX transmissions, times width between two
// consecutive trig pulses received from TX and decodes the time width to the
// appropriate morse code symbol it represents
void rx_listening_task(void);

// Retrieves the latest decoded symbol (strictly one of: DOT, DASH, NEXT_CHAR, SPACE).
// Returns true if a symbol is available, false otherwise.
bool rx_get_symbol(US_SYMBOL *symbol);

#endif /* RX_H */
