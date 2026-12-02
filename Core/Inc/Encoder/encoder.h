#ifndef ENCODER_H
#define ENCODER_H

#include <stdint.h>

#define DEBOUNCE_MS 15U

void encoder_init(void);                  // creates key_task and audio_task, call after tx_init()
void encoder_key_isr(uint16_t gpio_pin);  // call from HAL_GPIO_EXTI_Callback()

#endif
