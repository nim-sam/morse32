#include "Transmission/rx.h"
#include "Transmission/common.h"
#include <stdbool.h>

/* Echo is PA15 (TIM2_CH1). Fallback definitions if CubeMX labels are missing. */
#ifndef ECHO_RX_Pin
#define ECHO_RX_GPIO_Port GPIOA
#define ECHO_RX_Pin       GPIO_PIN_15
#endif

/* Minimum time between triggers of the RX module (datasheet: ~60 ms). */
#ifndef RX_MIN_CYCLE_MS
#define RX_MIN_CYCLE_MS 60U
#endif
/* Echo pulses shorter than this are glitches, not heard bursts. */
#ifndef RX_MIN_VALID_US
#define RX_MIN_VALID_US 150U
#endif
/* Echo fell within this long after a TX trigger => the TX burst was heard.
 * Only meaningful while TX and RX modules share this board (10 ms ~ 1.7 m). */
#ifndef RX_TX_LOCK_US
#define RX_TX_LOCK_US 10000U
#endif

typedef enum {
    RX_IDLE = 0,    /* ready to trigger a new listening window              */
    RX_WAIT_RISE,   /* triggered, waiting for Echo to go high               */
    RX_WAIT_FALL,   /* Echo high, waiting for burst heard or module timeout */
    RX_DONE         /* Echo fell; main loop must process the result         */
} rx_state_t;

static volatile rx_state_t s_state = RX_IDLE;
static volatile uint32_t   s_t_rise_us;
static volatile uint32_t   s_t_fall_us;
static volatile uint32_t   s_t_edge_us;   /* last edge of any kind */

static uint32_t s_arm_ms;
static uint32_t s_last_trig_ms;
static uint32_t s_last_status_ms;

static uint32_t s_windows, s_heard, s_timeouts, s_other, s_glitches;
static uint32_t s_stall_rise, s_stall_fall;
static uint32_t s_longest_us;   /* widest non-TX-locked window */

// Checks state of echo pin
// Returns true if echo pin is high, false otherwise
static inline bool echo_high(void)
{
    return HAL_GPIO_ReadPin(ECHO_RX_GPIO_Port, ECHO_RX_Pin) == GPIO_PIN_SET;
}

/* Interrupt context: record timestamps only. The edge type is taken from the
 * pin level, so a missed or stray edge cannot swap rise and fall. */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || htim->Channel != HAL_TIM_ACTIVE_CHANNEL_1) {
        return;
    }

    uint32_t c = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);
    s_t_edge_us = c;

    bool high = echo_high();

    if (high && s_state == RX_WAIT_RISE) {
        s_t_rise_us = c;
        s_state = RX_WAIT_FALL;
    } else if (!high && s_state == RX_WAIT_FALL) {
        s_t_fall_us = c;
        s_state = RX_DONE;
    }
    /* anything else: stray edge, ignore */
}

static void log_status(void)
{
    log_printf("[rx] win=%lu heard=%lu tmo=%lu other=%lu glitch=%lu stallR=%lu stallF=%lu longest=%lu us echo=%d\r\n",
               (unsigned long)s_windows, (unsigned long)s_heard,
               (unsigned long)s_timeouts, (unsigned long)s_other,
               (unsigned long)s_glitches, (unsigned long)s_stall_rise,
               (unsigned long)s_stall_fall, (unsigned long)s_longest_us,
               (int)echo_high());
}

/* Classify a finished Echo window:
 *   glitch  - pulse too short to be sound
 *   heard   - Echo fell shortly after OUR TX trigger (the link works)
 *   tmo     - long window not tied to TX (module ran to its own timeout)
 *   other   - short window not tied to TX (own echo, reflection, noise) */
static void handle_window(void)
{
    uint32_t width    = s_t_fall_us - s_t_rise_us;
    uint32_t tx_to_rx = s_t_fall_us - g_last_tx_trig_us;

    if (width < RX_MIN_VALID_US) {
        s_glitches++;
        return;
    }

    if (tx_to_rx < RX_TX_LOCK_US) {
        s_heard++;
        log_printf("[rx] #%lu tx->rx=%lu us  window=%lu us\r\n",
                   (unsigned long)s_heard, (unsigned long)tx_to_rx,
                   (unsigned long)width);
        return;
    }

    if (width > s_longest_us) s_longest_us = width;

    if (width >= RX_NO_ECHO_THRESHOLD_US) s_timeouts++;
    else                                   s_other++;
}

void rx_init(void)
{
    s_state = RX_IDLE;
    if (HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }
}

void rx_task(void)
{
    switch (s_state) {

    case RX_IDLE: {
        uint32_t now_ms = HAL_GetTick();

        if ((now_ms - s_last_status_ms) >= RX_STATUS_PERIOD_MS) {
            s_last_status_ms = now_ms;
            log_status();
        }

        /* Only re-trigger when the module is idle (Echo low), has been quiet
         * for the guard time, and the minimum cycle time has passed. */
        if (!echo_high() &&
            (now_us() - s_t_edge_us) >= RX_RETRIGGER_GUARD_US &&
            (now_ms - s_last_trig_ms) >= RX_MIN_CYCLE_MS) {
            s_state  = RX_WAIT_RISE;          /* set BEFORE the pulse */
            s_arm_ms = now_ms;
            s_last_trig_ms = now_ms;
            s_windows++;
            trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
        }
        break;
    }

    case RX_DONE:
        handle_window();
        s_state = RX_IDLE;
        break;

    case RX_WAIT_RISE:
    case RX_WAIT_FALL:
    default:
        if ((HAL_GetTick() - s_arm_ms) > RX_STALL_TIMEOUT_MS) {
            if (s_state == RX_WAIT_RISE) s_stall_rise++;
            else                         s_stall_fall++;
            s_state = RX_IDLE;
        }
        break;
    }
}
