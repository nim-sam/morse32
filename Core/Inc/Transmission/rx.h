#ifndef RX_H
#define RX_H

#include "common.h"
#include <stdint.h>
#include <stdbool.h>

/* Fallback width threshold: an Echo pulse shorter than this means a burst was
 * heard. rx_init() measures the module's real no-signal timeout with TX silent
 * and replaces this value automatically; this is only used if that fails.
 * Default matches this clone's measured ~135.6 ms timeout minus margin. */
#ifndef RX_NO_ECHO_THRESHOLD_US
#define RX_NO_ECHO_THRESHOLD_US 134000U
#endif

/* If Echo never completes within this time, abandon the window and retry. */
#ifndef RX_STALL_TIMEOUT_MS
#define RX_STALL_TIMEOUT_MS 400U
#endif

/* Starts TIM2 input capture on Echo. Call before tx_init(). */
void rx_init(void);

/* Main-context only (never call from an ISR). Processes captured edges,
 * pairs bursts into symbols and keeps the RX module re-armed. Must run
 * often: main loop AND inside any blocking wait. */
void rx_listening_task(void);

/* One decoded symbol, the measured period between its two bursts, and the
 * arrival time (now_us() units) of the burst that ended it. */
typedef struct {
    US_SYMBOL symbol;
    uint32_t  width_us;
    uint32_t  end_us;
} rx_decoded_t;

/* Pops the oldest decoded symbol with its measured width.
 * Returns true if one was available. */
bool rx_get_decoded(rx_decoded_t *out);

/* Same as rx_get_decoded() but returns only the symbol. */
bool rx_get_symbol(US_SYMBOL *symbol);

/* Prints queued debug events over UART. Call from the main loop only,
 * never from inside a timing-critical wait. */
void rx_debug_flush(void);

#endif /* RX_H */
