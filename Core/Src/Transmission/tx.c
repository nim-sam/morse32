#include "Transmission/tx.h"
#include "Transmission/rx.h"
#include "Transmission/common.h"

void tx_init(void) {
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_RESET);
}

void tx_send_pulse(void) {
    g_last_tx_trig_us = now_us();
    trig_pulse(TX_TRIG_GPIO_Port, TX_TRIG_Pin);
}

void tx_send_pulse_pair(US_SYMBOL_PERIOD_WIDTH width) {
    uint32_t wait_us = width * 1000U;
    uint32_t t1;

    if (width == 0U) {
        return;
    }

    /* Arm the RX window immediately before each burst so its Echo rising
     * edges are separated by exactly the encoded gap. */
    rx_arm_window();
    tx_send_pulse();
    t1 = now_us();

    while ((now_us() - t1) < (wait_us - 60U)) { }

    rx_arm_window();
    tx_send_pulse();
}

void tx_send_symbol(US_SYMBOL symbol) {
    US_SYMBOL_PERIOD_WIDTH width = us_symbol_width_ms(symbol);
    tx_send_pulse_pair(width);
}
