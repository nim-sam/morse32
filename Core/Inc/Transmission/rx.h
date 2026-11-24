#ifndef RX_H
#define RX_H

#include <stdint.h>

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

/* How often to print the windows/heard/timeouts/stalls summary. */
#ifndef RX_STATUS_PERIOD_MS
#define RX_STATUS_PERIOD_MS 1000U
#endif

/* Starts TIM2 input capture on Echo. Call before tx_init(). */
void rx_init(void);

/* Non-blocking: call every main-loop iteration. Keeps the RX module armed,
 * timestamps every burst it hears and logs it. */
void rx_task(void);

#endif /* RX_H */
