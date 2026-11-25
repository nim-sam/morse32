/**
 * morse_encoder.c
 * Press classification state machine. See morse_encoder.h for the rules.
 */
#include "Encoder/morse_encoder.h"

void morse_encoder_init(morse_encoder_t *enc, uint32_t dit_ms, uint8_t adaptive)
{
    enc->dit_ms      = dit_ms;
    enc->t_last_edge = 0;
    enc->key_down    = 0;
    enc->started     = 0;
    enc->gap_stage   = 2;   /* idle: nothing pending until the first press */
    enc->adaptive    = adaptive;
}

/* Moves the dit estimate 1/4 of the way toward what this press suggests.
 * A dot is 1 dit long, a dash 3 dits, so a dash's length is divided by 3.
 * Clamped so one odd press (or a stuck button) can't wreck the estimate. */
static void adapt_dit(morse_encoder_t *enc, uint32_t press_ms, morse_symbol_t sym)
{
    uint32_t sample = (sym == MORSE_DOT) ? press_ms : press_ms / 3U;
    uint32_t dit    = (3U * enc->dit_ms + sample) / 4U;

    if (dit < MORSE_DIT_MS_MIN) dit = MORSE_DIT_MS_MIN;
    if (dit > MORSE_DIT_MS_MAX) dit = MORSE_DIT_MS_MAX;
    enc->dit_ms = dit;
}

/* Outputs whichever gap symbols the silence since the last release has
 * earned and not yet sent. Each is sent at most once per gap. */
static int flush_gaps(morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT])
{
    uint32_t silence = now - enc->t_last_edge;  /* unsigned: wrap-safe */
    int n = 0;

    if (enc->gap_stage == 0 && silence >= MORSE_CHAR_GAP_DITS * enc->dit_ms) {
        out[n++] = MORSE_NEXTCHAR;
        enc->gap_stage = 1;
    }
    if (enc->gap_stage == 1 && silence >= MORSE_WORD_GAP_DITS * enc->dit_ms) {
        out[n++] = MORSE_WORDSPACE;
        enc->gap_stage = 2;
    }
    return n;
}

int morse_encoder_on_press(morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT])
{
    int n = 0;

    if (enc->key_down) {
        return 0;               /* already down: duplicate edge, ignore */
    }
    /* If the task woke for this press before its gap timeout ran, the gap
     * still has to be classified first, using the exact press time. */
    if (enc->started) {
        n = flush_gaps(enc, now, out);
    }
    enc->key_down    = 1;
    enc->started     = 1;
    enc->t_last_edge = now;
    return n;
}

int morse_encoder_on_release(morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT])
{
    uint32_t press_ms;
    morse_symbol_t sym;

    if (!enc->key_down) {
        return 0;               /* release without a press (e.g. held at boot) */
    }
    press_ms = now - enc->t_last_edge;
    sym = (press_ms < MORSE_DASH_THRESHOLD_DITS * enc->dit_ms) ? MORSE_DOT : MORSE_DASH;

    if (enc->adaptive) {
        adapt_dit(enc, press_ms, sym);
    }
    enc->key_down    = 0;
    enc->t_last_edge = now;
    enc->gap_stage   = 0;       /* a new gap starts now */
    out[0] = sym;
    return 1;
}

int morse_encoder_on_tick(morse_encoder_t *enc, uint32_t now, morse_symbol_t out[MORSE_MAX_OUT])
{
    if (!enc->started || enc->key_down) {
        return 0;
    }
    return flush_gaps(enc, now, out);
}

uint32_t morse_encoder_ms_until_deadline(const morse_encoder_t *enc, uint32_t now)
{
    uint32_t threshold_ms, elapsed;

    if (!enc->started || enc->key_down || enc->gap_stage >= 2) {
        return MORSE_NO_DEADLINE;
    }
    threshold_ms = (enc->gap_stage == 0 ? MORSE_CHAR_GAP_DITS : MORSE_WORD_GAP_DITS) * enc->dit_ms;
    elapsed = now - enc->t_last_edge;
    return (elapsed >= threshold_ms) ? 0U : threshold_ms - elapsed;
}
