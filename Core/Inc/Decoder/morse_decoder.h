#ifndef MORSE_DECODER_H
#define MORSE_DECODER_H

#include "main.h"

// Creates decoder_task, which turns received symbols into letters, sends each
// letter over BLE and prints each word on USART1.
void morse_decoder_init(void);
void morse_decoder_push(morse_symbol_t symbol);  // called by rx_task

#endif
