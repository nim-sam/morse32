#ifndef TX_H
#define TX_H

#include <stdint.h>

/* Interval between test pulses. */
#ifndef TX_PERIOD_MS
#define TX_PERIOD_MS 100U
#endif

/* Put the TX Trig pin in its idle (low) state. Call after rx_init(). */
void tx_init(void);

/* Fire one 40 kHz burst right now (one Trig pulse). */
void tx_send_pulse(void);

/* Non-blocking: call every main-loop iteration. Sends a pulse every
 * TX_PERIOD_MS. */
void tx_task(void);

#endif /* TX_H */
