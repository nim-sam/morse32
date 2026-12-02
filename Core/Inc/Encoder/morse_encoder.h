#ifndef MORSE_ENCODER_H
#define MORSE_ENCODER_H

#include <stdint.h>
#include "main.h"

#define DIT_MS           120U  // length of one dot, ~10 words per minute
#define DASH_MIN_DITS    2U    // a press at least this long is a dash
#define CHAR_GAP_DITS    3U    // silence that ends a letter
#define WORD_GAP_DITS    7U    // silence that ends a word

#define ENCODER_MAX_OUT  2     // most symbols one call can output
#define NO_DEADLINE      0xFFFFFFFFU

typedef struct {
    uint32_t last_edge_ms;
    uint8_t key_down;
    uint8_t started;    // set after the first press
    uint8_t gap_stage;  // 0 = nothing sent yet, 1 = NEXT_CHAR sent, 2 = SPACE sent
} morse_encoder_t;

void morse_encoder_init(morse_encoder_t *encoder);

// Each returns how many symbols were written to out
int morse_encoder_on_press(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out);
int morse_encoder_on_release(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out);
int morse_encoder_on_tick(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out);

// Time until on_tick() has a gap symbol to send, or NO_DEADLINE
uint32_t morse_encoder_ms_until_deadline(morse_encoder_t *encoder, uint32_t now_ms);

#endif
