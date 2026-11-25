#include "Transmission/rx.h"
#include "Transmission/common.h"
#include <stdbool.h>
#include <stddef.h>

/* Echo is PA15 (TIM2_CH1). Fallback definitions if CubeMX labels are missing. */
#ifndef ECHO_RX_Pin
#define ECHO_RX_GPIO_Port GPIOA
#define ECHO_RX_Pin       GPIO_PIN_15
#endif

typedef enum {
    RX_IDLE = 0,    /* ready to be armed for a new burst window            */
    RX_WAIT_RISE,   /* triggered, waiting for Echo to go high              */
    RX_WAIT_FALL    /* Echo high, waiting for it to fall                   */
} rx_hw_state_t;

static volatile rx_hw_state_t s_state = RX_IDLE;
static volatile uint32_t      s_t_rise_us;
static volatile uint32_t      s_t_fall_us;
static volatile uint32_t      s_t_edge_us;

/* ISR -> main loop handoff. TX blocks the main loop for a whole symbol, so
 * several edges can arrive before they are drained; keep them in order. */
#define RX_EDGE_QUEUE_SIZE 8U

typedef enum {
    RX_EDGE_RISE = 0,
    RX_EDGE_FALL
} rx_edge_type_t;

typedef struct {
    volatile uint32_t      value_us;  /* rise: timestamp, fall: pulse width */
    volatile rx_edge_type_t type;
} rx_edge_t;

static volatile rx_edge_t    s_edge_queue[RX_EDGE_QUEUE_SIZE];
static volatile uint8_t      s_edge_head;
static volatile uint8_t      s_edge_tail;
static volatile uint32_t     s_edge_overflow;

static inline void edge_push(rx_edge_type_t type, uint32_t value_us)
{
    if ((uint8_t)(s_edge_tail - s_edge_head) >= RX_EDGE_QUEUE_SIZE) {
        s_edge_overflow++;
        return;
    }
    s_edge_queue[s_edge_tail].value_us = value_us;
    s_edge_queue[s_edge_tail].type = type;
    s_edge_tail = (uint8_t)(s_edge_tail + 1U);
}

static bool edge_pop(rx_edge_t *edge)
{
    if (s_edge_head == s_edge_tail) {
        return false;
    }
    *edge = s_edge_queue[s_edge_head];
    s_edge_head = (uint8_t)(s_edge_head + 1U);
    return true;
}

static uint32_t s_arm_ms;
static uint32_t s_last_trig_ms;

/* Pairing state for the two bursts of one symbol. */
static uint32_t s_prev_rise_us;
static bool     s_have_prev_rise;

static volatile US_SYMBOL s_decoded_symbol;
static volatile bool      s_symbol_ready = false;

static inline bool echo_high(void)
{
    return HAL_GPIO_ReadPin(ECHO_RX_GPIO_Port, ECHO_RX_Pin) == GPIO_PIN_SET;
}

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
        edge_push(RX_EDGE_RISE, c);
        s_state = RX_WAIT_FALL;
    } else if (!high && s_state == RX_WAIT_FALL) {
        s_t_fall_us = c;
        edge_push(RX_EDGE_FALL, c - s_t_rise_us);
        s_state = RX_IDLE;
    }
}

void rx_init(void)
{
    s_state = RX_IDLE;
    s_edge_head = 0;
    s_edge_tail = 0;
    s_edge_overflow = 0;
    s_have_prev_rise = false;
    s_symbol_ready = false;
    s_arm_ms = 0;
    s_last_trig_ms = 0;
    s_prev_rise_us = 0;

    if (HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }
}

bool rx_arm_window(void)
{
    uint32_t now_ms = HAL_GetTick();

    if (s_state != RX_IDLE || echo_high()) {
        return false;
    }
    if ((now_us() - s_t_edge_us) < RX_RETRIGGER_GUARD_US) {
        return false;
    }
    if ((now_ms - s_last_trig_ms) < RX_MIN_CYCLE_MS) {
        return false;
    }

    s_state = RX_WAIT_RISE;
    s_arm_ms = now_ms;
    s_last_trig_ms = now_ms;
    trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
    return true;
}

static bool decode_gap_us(uint32_t gap, US_SYMBOL *symbol)
{
    if (gap < RX_MIN_GAP_US || gap > RX_SYMBOL_MAX_US) {
        return false;
    }
    if (gap < RX_DOT_MAX_US) {
        *symbol = DOT;
    } else if (gap < RX_DASH_MAX_US) {
        *symbol = DASH;
    } else if (gap < RX_NEXT_MAX_US) {
        *symbol = NEXT_CHAR;
    } else {
        *symbol = SPACE;
    }
    return true;
}

void rx_listening_task(void)
{
    uint32_t now_ms = HAL_GetTick();

    if ((s_state == RX_WAIT_RISE || s_state == RX_WAIT_FALL) &&
        (now_ms - s_arm_ms) > RX_STALL_TIMEOUT_MS) {
        s_state = RX_IDLE;
    }

    rx_edge_t edge;
    while (edge_pop(&edge)) {
        if (edge.type == RX_EDGE_FALL) {
            continue;
        }

        uint32_t rise = edge.value_us;
        if (!s_have_prev_rise || (rise - s_prev_rise_us) > RX_FRAME_RESET_US) {
            s_prev_rise_us = rise;
            s_have_prev_rise = true;
            continue;
        }

        uint32_t gap = rise - s_prev_rise_us;
        s_have_prev_rise = false;

        US_SYMBOL symbol;
        if (decode_gap_us(gap, &symbol)) {
            s_decoded_symbol = symbol;
            s_symbol_ready = true;
        }
    }

    if (s_edge_overflow != 0U) {
        log_printf("[RX DBG] edge queue overflow=%lu\r\n",
                   (unsigned long)s_edge_overflow);
        s_edge_overflow = 0;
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
