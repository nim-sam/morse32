#include "Transmission/common.h"
#include "cmsis_os.h"
#include <stdarg.h>
#include <stdio.h>

void common_init(void)
{
    // Enable the cycle counter used by delay_us()
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    // Start TIM2, used by now_us()
    if (HAL_TIM_Base_Start(&htim2) != HAL_OK) {
        Error_Handler();
    }
}

void delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t cycles = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < cycles) {
    }
}

uint32_t now_us(void)
{
    return __HAL_TIM_GET_COUNTER(&htim2);
}

void trig_pulse(GPIO_TypeDef *port, uint16_t pin)
{
    HAL_GPIO_WritePin(port, pin, GPIO_PIN_SET);
    delay_us(TRIG_PULSE_US);
    HAL_GPIO_WritePin(port, pin, GPIO_PIN_RESET);
}

void log_printf(const char *fmt, ...)
{
    char buffer[128];
    va_list args;

    va_start(args, fmt);
    int length = vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    if (length <= 0) {
        return;
    }
    if (length >= (int)sizeof(buffer)) {
        length = sizeof(buffer) - 1;
    }
    HAL_UART_Transmit(&huart1, (uint8_t *)buffer, length, 100);
}

// TEMPORARY: prints e.g. "T." when a dot is queued, "R." when one is received
// ('/' = NEXT_CHAR, '_' = SPACE)
void log_symbol(char label, morse_symbol_t symbol)
{
    char text[4] = { label, ".-/_"[symbol], '\r', '\n' };

    while (HAL_UART_Transmit(&huart1, (uint8_t *)text, 4, 100) == HAL_BUSY) {
        osDelay(1);  // another task is printing
    }
}
