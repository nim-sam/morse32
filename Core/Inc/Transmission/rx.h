#ifndef RX_H
#define RX_H

#include "common.h"
#include <stdint.h>
#include <stdbool.h>

/* The HC-SR04 Echo pin rises just after its own Trig pulse and falls when a
 * burst is detected (or at its internal timeout). We trigger the RX module in
 * lockstep with each TX burst, so the gap between consecutive Echo rising
 * edges is the symbol gap encoded by TX. */

/* Minimum quiet time after the last Echo edge before re-arming the module. */
#ifndef RX_RETRIGGER_GUARD_US
#define RX_RETRIGGER_GUARD_US 1000U
#endif

/* Minimum interval between two RX triggers. The RX module has no transmitter,
 * so the usual 60 ms acoustic settle time is not needed. */
#ifndef RX_MIN_CYCLE_MS
#define RX_MIN_CYCLE_MS 50U
#endif

/* Ignore a window if Echo never completed within this time. */
#ifndef RX_STALL_TIMEOUT_MS
#define RX_STALL_TIMEOUT_MS 400U
#endif

/* Midpoint boundaries (in us) between adjacent encoded widths (in ms). */
#define RX_GAP_MIDPOINT_US(a_ms, b_ms) (((uint32_t)(a_ms) + (uint32_t)(b_ms)) * 500UL)
#define RX_DOT_MAX_US    RX_GAP_MIDPOINT_US(DOT_WIDTH, DASH_WIDTH)
#define RX_DASH_MAX_US   RX_GAP_MIDPOINT_US(DASH_WIDTH, NEXT_CHAR_WIDTH)
#define RX_NEXT_MAX_US   RX_GAP_MIDPOINT_US(NEXT_CHAR_WIDTH, SPACE_WIDTH)

#define RX_MIN_GAP_US      30000UL
#define RX_SYMBOL_MAX_US   ((uint32_t)(SPACE_WIDTH + 20U) * 1000UL)
#define RX_FRAME_RESET_US  500000UL

/* Start TIM2 input capture on Echo. Call before tx_init(). */
void rx_init(void);

/* Trigger one RX listening window. Returns false if the module is busy. */
bool rx_arm_window(void);

/* Process captured edges and publish decoded symbols. Call from main loop. */
void rx_listening_task(void);

// Retrieves the latest decoded symbol (strictly one of: DOT, DASH, NEXT_CHAR, SPACE).
// Returns true if a symbol is available, false otherwise.
bool rx_get_symbol(US_SYMBOL *symbol);

#endif /* RX_H */
