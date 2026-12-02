#include "Encoder/morse_encoder.h"

void morse_encoder_init(morse_encoder_t *encoder)
{
    encoder->last_edge_ms = 0;
    encoder->key_down = 0;
    encoder->started = 0;
    encoder->gap_stage = 2;  // nothing to send until the first press
}

// Sends NEXT_CHAR and/or SPACE once the silence is long enough
static int send_gaps(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out)
{
    uint32_t silence_ms = now_ms - encoder->last_edge_ms;
    int count = 0;

    if (encoder->gap_stage == 0 && silence_ms >= CHAR_GAP_DITS * DIT_MS) {
        out[count] = NEXT_CHAR;
        count++;
        encoder->gap_stage = 1;
    }
    if (encoder->gap_stage == 1 && silence_ms >= WORD_GAP_DITS * DIT_MS) {
        out[count] = SPACE;
        count++;
        encoder->gap_stage = 2;
    }
    return count;
}

int morse_encoder_on_press(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out)
{
    int count = 0;

    if (encoder->key_down) {
        return 0;
    }
    // The gap before this press may not have been sent yet
    if (encoder->started) {
        count = send_gaps(encoder, now_ms, out);
    }
    encoder->key_down = 1;
    encoder->started = 1;
    encoder->last_edge_ms = now_ms;
    return count;
}

int morse_encoder_on_release(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out)
{
    uint32_t press_ms;

    if (!encoder->key_down) {
        return 0;
    }
    press_ms = now_ms - encoder->last_edge_ms;
    if (press_ms < DASH_MIN_DITS * DIT_MS) {
        out[0] = DOT;
    } else {
        out[0] = DASH;
    }
    encoder->key_down = 0;
    encoder->last_edge_ms = now_ms;
    encoder->gap_stage = 0;
    return 1;
}

int morse_encoder_on_tick(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out)
{
    if (!encoder->started || encoder->key_down) {
        return 0;
    }
    return send_gaps(encoder, now_ms, out);
}

uint32_t morse_encoder_ms_until_deadline(morse_encoder_t *encoder, uint32_t now_ms)
{
    uint32_t gap_ms;
    uint32_t elapsed_ms;

    if (!encoder->started || encoder->key_down || encoder->gap_stage >= 2) {
        return NO_DEADLINE;
    }
    if (encoder->gap_stage == 0) {
        gap_ms = CHAR_GAP_DITS * DIT_MS;
    } else {
        gap_ms = WORD_GAP_DITS * DIT_MS;
    }
    elapsed_ms = now_ms - encoder->last_edge_ms;
    if (elapsed_ms >= gap_ms) {
        return 0;
    }
    return gap_ms - elapsed_ms;
}
