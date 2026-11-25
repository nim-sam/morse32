#include "Transmission/rx.h"
#include "Transmission/common.h"
#include <stdbool.h>
#include <stddef.h>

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

typedef enum {
    RX_IDLE = 0,    /* ready to trigger a new listening window              */
    RX_WAIT_RISE,   /* triggered, waiting for Echo to go high               */
    RX_WAIT_FALL,   /* Echo high, waiting for burst heard or module timeout */
    RX_DONE         /* Echo fell; main loop must process the result         */
} rx_hw_state_t;

typedef enum {
    DEC_WAIT_PULSE_1 = 0,
    DEC_WAIT_PULSE_2,
    DEC_WAIT_PULSE_2_FINISH
} dec_state_t;

static volatile rx_hw_state_t s_state = RX_IDLE;
static volatile uint32_t       s_t_rise_us;
static volatile uint32_t       s_t_fall_us;
static volatile uint32_t       s_t_edge_us;

static uint32_t s_arm_ms;
static uint32_t s_last_trig_ms;

static dec_state_t s_dec_state = DEC_WAIT_PULSE_1;
static uint32_t    s_t_fall_1 = 0;

static volatile US_SYMBOL s_decoded_symbol;
static volatile bool      s_symbol_ready = false;

// Checks state of echo pin
// Returns true if echo pin is high, false otherwise
static inline bool echo_high(void)
{
    return HAL_GPIO_ReadPin(ECHO_RX_GPIO_Port, ECHO_RX_Pin) == GPIO_PIN_SET;
}

// Handles interrupt requests from TIM2 and timestamps values at which a rising
// edge or falling edge was detected from the US sensor
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || htim->Channel != HAL_TIM_ACTIVE_CHANNEL_1) {
        return;
    }

    uint32_t c = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);
    s_t_edge_us = c;

    bool high = echo_high();

    // Identifying if the recorded edge is a rising or falling edge
    if (high && s_state == RX_WAIT_RISE) {
        s_t_rise_us = c;
        s_state = RX_WAIT_FALL;

        // At second rising edge: call rx_listening_task immediately to decode symbol
        if (s_dec_state == DEC_WAIT_PULSE_2) {
            rx_listening_task();
        }
    } else if (!high && s_state == RX_WAIT_FALL) {
        s_t_fall_us = c;
        s_state = RX_DONE;

        // Falling edge: pulse window complete! Advance decoder state
        rx_listening_task();
    }
}

void rx_init(void) {
    s_state = RX_IDLE;
    s_dec_state = DEC_WAIT_PULSE_1;
    s_symbol_ready = false;
    if (HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }

    // Trigger initial listening window
    s_state = RX_WAIT_RISE;
    s_arm_ms = HAL_GetTick();
    s_last_trig_ms = HAL_GetTick();
    trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
}

void rx_listening_task(void)
{
    uint32_t now_ms = HAL_GetTick();

    // Decode symbol when called at the second rising edge
    if (s_dec_state == DEC_WAIT_PULSE_2 && s_state == RX_WAIT_FALL) {
        uint32_t timing = s_t_rise_us - s_t_fall_1;
        uint32_t timing_val = timing;

        // Handle scale gracefully whether in microseconds or milliseconds
        if (timing_val >= 1000U) {
            timing_val = (timing_val + 500U) / 1000U;
        }

        if (timing_val >= (DOT_WIDTH - US_SYMBOL_TOLERANCE) &&
            timing_val <= (DOT_WIDTH + US_SYMBOL_TOLERANCE)) {
            s_decoded_symbol = DOT;
            s_symbol_ready = true;
        } else if (timing_val >= (DASH_WIDTH - US_SYMBOL_TOLERANCE) &&
                   timing_val <= (DASH_WIDTH + US_SYMBOL_TOLERANCE)) {
            s_decoded_symbol = DASH;
            s_symbol_ready = true;
        } else if (timing_val >= (NEXT_CHAR_WIDTH - US_SYMBOL_TOLERANCE) &&
                   timing_val <= (NEXT_CHAR_WIDTH + US_SYMBOL_TOLERANCE)) {
            s_decoded_symbol = NEXT_CHAR;
            s_symbol_ready = true;
        } else if (timing_val >= (SPACE_WIDTH - US_SYMBOL_TOLERANCE) &&
                   timing_val <= (SPACE_WIDTH + US_SYMBOL_TOLERANCE)) {
            s_decoded_symbol = SPACE;
            s_symbol_ready = true;
        }

        s_dec_state = DEC_WAIT_PULSE_2_FINISH;
        return;
    }

    // Timeout check: if waiting for Pulse 2 takes too long, reset to Pulse 1
    if (s_dec_state == DEC_WAIT_PULSE_2 &&
        (now_ms - s_last_trig_ms) > (SPACE_WIDTH + US_SYMBOL_TOLERANCE + 50U)) {
        s_dec_state = DEC_WAIT_PULSE_1;
    }

    // Stall recovery for sensor
    if ((s_state == RX_WAIT_RISE || s_state == RX_WAIT_FALL) &&
        (now_ms - s_arm_ms) > RX_STALL_TIMEOUT_MS) {
        s_state = RX_IDLE;
        if (s_dec_state == DEC_WAIT_PULSE_2_FINISH) {
            s_dec_state = DEC_WAIT_PULSE_1;
        }
    }

    // Process completed echo window
    if (s_state == RX_DONE) {
        uint32_t width = s_t_fall_us - s_t_rise_us;
        s_state = RX_IDLE;

        if (width >= RX_MIN_VALID_US && width < RX_NO_ECHO_THRESHOLD_US) {
            if (s_dec_state == DEC_WAIT_PULSE_1) {
                // Pulse 1 received fully: record falling edge timestamp and transition to DEC_WAIT_PULSE_2
                s_t_fall_1 = s_t_fall_us;
                s_dec_state = DEC_WAIT_PULSE_2;
            } else if (s_dec_state == DEC_WAIT_PULSE_2_FINISH) {
                // Pulse 2 finished: ready for next symbol pair
                s_dec_state = DEC_WAIT_PULSE_1;
            }
        }
    }

    // Keep RX module armed if idle
    if (s_state == RX_IDLE) {
        if (!echo_high() &&
            (now_us() - s_t_edge_us) >= RX_RETRIGGER_GUARD_US &&
            (now_ms - s_last_trig_ms) >= RX_MIN_CYCLE_MS) {
            s_state = RX_WAIT_RISE;
            s_arm_ms = now_ms;
            s_last_trig_ms = now_ms;
            trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
        }
    }
}

bool rx_get_symbol(US_SYMBOL *symbol)
{
    if (s_symbol_ready && symbol != NULL) {
        *symbol = s_decoded_symbol;
        s_symbol_ready = false;
        return true;
    }
    return false;
}
