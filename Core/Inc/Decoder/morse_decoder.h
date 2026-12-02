#ifndef MORSE_DECODER_H
#define MORSE_DECODER_H

#include "main.h"

// Creates the symbol queue and decoder_task. decoder_task waits for symbols,
// turns them into letters, sends each letter over BLE and prints each word
// on USART1.
void morse_decoder_init(void);
void morse_decoder_push(morse_symbol_t symbol);  // queues a symbol, doesn't block

#endif
