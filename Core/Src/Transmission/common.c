#include "Transmission/common.h"
#include <stdarg.h>
#include <stdio.h>

volatile uint32_t g_last_tx_trig_us = 0;

US_SYMBOL_PERIOD_WIDTH us_symbol_width_ms(US_SYMBOL symbol) {
    switch (symbol) {
        case DOT:       return DOT_WIDTH;
        case DASH:      return DASH_WIDTH;
        case NEXT_CHAR: return NEXT_CHAR_WIDTH;
        case SPACE:     return SPACE_WIDTH;
        default:        return 0U;
    }
}

void common_init(void) {
    /* Enable the DWT cycle counter used by delay_us(). */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

void delay_us(uint32_t us) {
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < ticks) { }
}

uint32_t now_us(void) {
    return __HAL_TIM_GET_COUNTER(&htim2);
}

void trig_pulse(GPIO_TypeDef *port, uint16_t pin) {
    HAL_GPIO_WritePin(port, pin, GPIO_PIN_SET);
    delay_us(TRIG_PULSE_US);
    HAL_GPIO_WritePin(port, pin, GPIO_PIN_RESET);
}

void log_printf(const char *fmt, ...) {
    char buf[128];
    va_list ap;

    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);

    if (n <= 0) return;
    if (n >= (int)sizeof buf) n = (int)sizeof buf - 1;

    HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)n, 100);
}
