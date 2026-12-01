/**
 * encoder_tasks.h
 * Encoding subsystem (TX board): FreeRTOS tasks, queues and the button hook.
 *
 *   Morse key (EXTI) --keyEdgeQ--> KeyTask --audioCmdQ--> AudioTask -> speaker
 *                                     |
 *                                     +----txSymbolQ--> TxTask -> tx_send_symbol()
 *                                                                 (Transmission)
 */
#ifndef ENCODER_TASKS_H
#define ENCODER_TASKS_H

#include <stdint.h>

/* Button debounce: an edge counts only if the pin still shows the new level
 * this long after it. The tone starts after this delay, so keep it short. */
#define MORSE_DEBOUNCE_MS     15U

/* 1 = learn the user's speed from their dots and dashes (see morse_encoder.c),
 * 0 = always use MORSE_DIT_MS_DEFAULT. */
#define MORSE_ADAPTIVE_DIT     0U

/* Creates the encoder's queues and tasks and starts the audio hardware.
 * Call once on the TX board, after the MX_..._Init() calls and before
 * osKernelStart(). */
void Encoder_Init(void);

/* Call this from HAL_GPIO_EXTI_Callback() in main.c (there can only be one
 * HAL_GPIO_EXTI_Callback in the project, and the mode button needs it too). */
void Encoder_EXTI_Callback(uint16_t GPIO_Pin);

/* Symbols lost because the TX queue was full (should stay 0). */
extern volatile uint32_t encoder_dropped_symbols;

#endif /* ENCODER_TASKS_H */
