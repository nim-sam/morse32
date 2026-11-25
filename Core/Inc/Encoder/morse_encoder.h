/**
 * morse_encoder.h
 * Press classification: button press/release times -> Morse symbols.
 *
 * Pure logic, no HAL or FreeRTOS calls, so it can be unit tested on a PC
 * (see test/test_morse_encoder.c). KeyTask in encoder_tasks.c feeds it.
 *
 * Timing rules (ITU Morse, measured in "dits"):
 *   dot = 1, dash = 3, gap inside a letter = 1, between letters = 3,
 *   between words = 7.
 * People are not exact, so each decision uses the midpoint as a threshold:
 *   press   <  2 dits -> DOT,        press >= 2 dits -> DASH
 *   silence >= 2 dits -> NEXTCHAR,   silence >= 5 dits -> WORDSPACE
 */
#ifndef MORSE_ENCODER_H
#define MORSE_ENCODER_H

#include <stdint.h>
#include "Encoder/morse_types.h"

/* ---- Tuning ------------------------------------------------------------ */
#ifndef MORSE_DIT_MS_DEFAULT
#define MORSE_DIT_MS_DEFAULT        120U  /* starting dit length (ms), ~10 WPM */
#endif
#define MORSE_DIT_MS_MIN             60U  /* adaptive dit is clamped to this  */
#define MORSE_DIT_MS_MAX            400U  /* range so it can't run away       */
#define MORSE_DASH_THRESHOLD_DITS     2U  /* press >= this -> DASH            */
#define MORSE_CHAR_GAP_DITS           3U  /* silence >= this -> NEXTCHAR      */
#define MORSE_WORD_GAP_DITS           7U  /* silence >= this -> WORDSPACE     */

/* Max symbols one call can output (a press can flush NEXTCHAR + WORDSPACE). */
#define MORSE_MAX_OUT                 2

/* Returned by morse_encoder_ms_until_deadline() when nothing is pending. */
#define MORSE_NO_DEADLINE    0xFFFFFFFFU

typedef struct {
    uint32_t dit_ms;       /* current dit length estimate (ms)                */
    uint32_t t_last_edge;  /* time of the last accepted press or release (ms) */
    uint8_t  key_down;     /* 1 while the button is held                      */
    uint8_t  started;      /* 1 after the first press; no gaps before that    */
    uint8_t  gap_stage;    /* after a release: 0 = nothing sent yet,
                              1 = NEXTCHAR sent, 2 = WORDSPACE sent (idle)    */
    uint8_t  adaptive;     /* 1 = learn the user's speed from their presses   */
} morse_encoder_t;

void morse_encoder_init(morse_encoder_t *enc, uint32_t dit_ms, uint8_t adaptive);

/* Each returns how many symbols it wrote to out[] (0..MORSE_MAX_OUT).
 * `now` is a millisecond timestamp (HAL_GetTick()); wrap-around is safe. */
int morse_encoder_on_press  (morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT]);
int morse_encoder_on_release(morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT]);
int morse_encoder_on_tick   (morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT]);

/* How long (ms) until on_tick() would output the next gap symbol, so the
 * task can sleep exactly that long. MORSE_NO_DEADLINE if nothing is pending. */
uint32_t morse_encoder_ms_until_deadline(const morse_encoder_t *enc, uint32_t now);

#endif /* MORSE_ENCODER_H */
