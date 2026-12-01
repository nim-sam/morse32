/**
 * encoder_link.c
 * Encoder -> Transmission handoff: the encoder's us_send(c).
 *
 * TxTask (encoder_tasks.c) calls us_send() once per symbol, in order:
 * '.' '-' '/' ' '. What happens next depends on what's in the build:
 *
 *   1. No Transmission files            -> print the symbol on USART1
 *                                          (lets the encoder be tested alone)
 *   2. Transmission present, its self-test task sending (MORSE_SELFTEST
 *      not 0, the default in main.c)    -> drop the symbol: only one task
 *                                          may call tx_send_symbol(), and the
 *                                          self-test already does
 *   3. Transmission present, built with -DMORSE_SELFTEST=0
 *                                       -> send it over ultrasound with
 *                                          Transmission's tx_send_symbol()
 *
 * This file only USES the Transmission API (tx.h / common.h). It changes
 * nothing in the Transmission code.
 */
#include "Encoder/morse_types.h"
#include "main.h"

#if defined(__has_include)
#  if __has_include("Transmission/tx.h")
#    define ENCODER_HAVE_TRANSMISSION 1
#  endif
#endif
#ifndef ENCODER_HAVE_TRANSMISSION
#  define ENCODER_HAVE_TRANSMISSION 0
#endif

/* Follow Transmission's own switch (main.c): its self-test owns TX unless the
 * build sets MORSE_SELFTEST=0, e.g.
 *   make C_DEFS="-DUSE_HAL_DRIVER -DSTM32L4S5xx -DARM_MATH_CM4 -DMORSE_SELFTEST=0"
 * Both files see the same -D, so they can never send at the same time. */
#if ENCODER_HAVE_TRANSMISSION && defined(MORSE_SELFTEST) && (MORSE_SELFTEST == 0)
#  define ENCODER_DRIVES_TX 1
#else
#  define ENCODER_DRIVES_TX 0
#endif

#if ENCODER_DRIVES_TX
#include "Transmission/tx.h"
#endif

#if ENCODER_DRIVES_TX || !ENCODER_HAVE_TRANSMISSION
extern UART_HandleTypeDef huart1;

/* Fixed strings only (no printf formatting), so TxTask's 256-word stack is
 * plenty. Short blocking writes; the timeout keeps a busy UART from hanging. */
static void uart_puts(const char *s, uint16_t len)
{
    HAL_UART_Transmit(&huart1, (uint8_t *)s, len, 20);
}
#endif

#if ENCODER_DRIVES_TX

/* Encoder symbol -> Transmission symbol (DOT=0, DASH=1, NEXT_CHAR=2, SPACE=3,
 * from Transmission/common.h). Returns 0 for anything that isn't a symbol. */
static int to_us_symbol(char c, US_SYMBOL *out)
{
    switch (c) {
        case MORSE_DOT:       *out = DOT;       return 1;
        case MORSE_DASH:      *out = DASH;      return 1;
        case MORSE_NEXTCHAR:  *out = NEXT_CHAR; return 1;
        case MORSE_WORDSPACE: *out = SPACE;     return 1;
        default:                                return 0;
    }
}

/* 1 = print "TX DOT" etc. on USART1 when each symbol is sent. On the sending
 * board nothing else prints (the decoder only prints received text). */
#ifndef ENCODER_LINK_LOG
#define ENCODER_LINK_LOG 1
#endif

void us_send(char c)
{
    US_SYMBOL s;
    if (!to_us_symbol(c, &s)) {
        return;
    }
#if ENCODER_LINK_LOG
    switch (s) {
        case DOT:       uart_puts("TX DOT\r\n", 8);        break;
        case DASH:      uart_puts("TX DASH\r\n", 9);       break;
        case NEXT_CHAR: uart_puts("TX NEXT_CHAR\r\n", 14); break;
        default:        uart_puts("TX SPACE\r\n", 10);     break;
    }
#endif
    /* Blocks ~165-195 ms while Transmission fires the symbol's pulses. The
     * encoder's 64-symbol queue absorbs this, so keying never waits on it. */
    (void)tx_send_symbol(s);
}

#elif ENCODER_HAVE_TRANSMISSION

/* The transmission self-test is sending: stay off the ultrasound, and off the
 * UART too, since the self-test and the decoder's print task both use it. */
void us_send(char c)
{
    (void)c;
}

#else

/* Encoder alone: print each symbol, e.g. ".../---/.../ " plus a new line
 * after each word. */
void us_send(char c)
{
    if (!morse_symbol_is_valid(c)) {
        return;
    }
    uart_puts(&c, 1);
    if (c == MORSE_WORDSPACE) {
        uart_puts("\r\n", 2);
    }
}

#endif
