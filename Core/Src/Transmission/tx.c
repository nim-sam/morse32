#include "Transmission/tx.h"
#include "Transmission/common.h"

static uint32_t s_last_ms;

void tx_init(void) {
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_RESET);
    s_last_ms = HAL_GetTick();
}

void tx_send_pulse(void) {
    /* Timestamp first so RX can compute TX->RX delay. */
    g_last_tx_trig_us = now_us();
    trig_pulse(TX_TRIG_GPIO_Port, TX_TRIG_Pin);
}

void tx_send_pulse_pair(US_SYMBOL_PERIOD_WIDTH width) {
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_SET);
    delay_us(TRIG_PULSE_US);
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_RESET);

    delay_us(width * 1000U);

    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_SET);
    delay_us(TRIG_PULSE_US);
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_RESET);
}

void tx_send_symbol(US_SYMBOL symbol) {
    switch (symbol) {
        case DOT:
            tx_send_pulse_pair(DOT_WIDTH);
            break;
        case DASH:
            tx_send_pulse_pair(DASH_WIDTH);
            break;
        case NEXT_CHAR:
            tx_send_pulse_pair(NEXT_CHAR_WIDTH);
            break;
        case SPACE:
            tx_send_pulse_pair(SPACE_WIDTH);
            break;
        default:
            break;
    }
}
