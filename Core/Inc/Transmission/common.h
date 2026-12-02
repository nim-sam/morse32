#ifndef COMMON_H
#define COMMON_H

#include "main.h"
#include <stdint.h>

extern UART_HandleTypeDef huart1;
extern TIM_HandleTypeDef htim2;

#define TRIG_PULSE_US 12U  // HC-SR04 needs at least 10 us

// A symbol is sent as the time between two ultrasonic pulses.
// The TX sensor ignores triggers for ~136 ms after each pulse, so the
// shortest period (DOT) has to be longer than that.
#define SYMBOL_TOLERANCE_MS  3U
#define SYMBOL_STEP_MS       10U
#define DOT_PERIOD_MS        165U
#define DASH_PERIOD_MS       (DOT_PERIOD_MS + SYMBOL_STEP_MS)
#define NEXT_CHAR_PERIOD_MS  (DOT_PERIOD_MS + 2U * SYMBOL_STEP_MS)
#define SPACE_PERIOD_MS      (DOT_PERIOD_MS + 3U * SYMBOL_STEP_MS)

void common_init(void);
void delay_us(uint32_t us);
uint32_t now_us(void);  // 1 MHz counter from TIM2, started by common_init()
void trig_pulse(GPIO_TypeDef *port, uint16_t pin);
void log_printf(const char *fmt, ...);
void log_symbol(char label, morse_symbol_t symbol);  // TEMPORARY, for debugging

#endif
