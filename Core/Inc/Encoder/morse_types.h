/**
 * morse_types.h
 * Shared Morse symbol types for the whole team:
 *   - Encoding subsystem (David)      produces these symbols
 *   - Transmission subsystem (Nadeem) carries them over ultrasound
 *   - Decoding subsystem (Alex)       turns them back into ASCII
 *
 * We do NOT transmit time-based Morse. The encoder classifies the user's
 * button timing into one of the 4 symbols below, and only the symbols travel.
 *
 * Each value is a printable ASCII character, so a symbol:
 *   - fits the agreed `void us_send(char c)` interface with no conversion
 *   - prints directly over UART when debugging (".-/ ")
 *
 * The gap between dots/dashes inside one letter (1 dit) is NOT a symbol:
 * it is implied by two marks arriving one after the other.
 */
#ifndef MORSE_TYPES_H
#define MORSE_TYPES_H

#include <stdint.h>

typedef enum {
    MORSE_DOT       = '.',  /* short press  (~1 dit)                        */
    MORSE_DASH      = '-',  /* long press   (~3 dits)                       */
    MORSE_NEXTCHAR  = '/',  /* gap of ~3 dits: current letter is finished   */
    MORSE_WORDSPACE = ' '   /* gap of ~7 dits: current word is finished.
                               Always sent right AFTER a MORSE_NEXTCHAR.    */
} morse_symbol_t;

/* 1 if c is one of the 4 symbols above, 0 otherwise. */
static inline int morse_symbol_is_valid(char c)
{
    return (c == MORSE_DOT) || (c == MORSE_DASH) ||
           (c == MORSE_NEXTCHAR) || (c == MORSE_WORDSPACE);
}

/**
 * Entry point of the transmission subsystem (Nadeem).
 * Called by the encoder's TxTask, one symbol at a time, in order.
 * It may block while the ultrasonic pulses are sent: the encoder
 * queues symbols, so button handling never waits on it.
 */
void us_send(char c);

#endif /* MORSE_TYPES_H */
