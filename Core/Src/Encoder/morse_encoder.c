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

    // if the button was released and not pressed for a time greater than the threshold for a next_char, a char gap is palced in the output buffer
    // this output buffer is of length 2 since a space is this buffer always holds both a next_char and a word_space once the user lets go.
    // If the user is still keying, it will only hold one symbol.
    // This buffer does not need a mutex lock since only one thread reads it and the other writes, so no race cond.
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

    // return if key is still actively pressed
    if (encoder->key_down) {
        return 0;
    }
    // The gap before this press may not have been sent yet, so do it to clear the output buffer first.
    if (encoder->started) {
        count = send_gaps(encoder, now_ms, out);
    }
    encoder->key_down = 1;
    encoder->started = 1;
    encoder->last_edge_ms = now_ms;
    return count;
}


// classifies the length of the button hold that just occured depending on the duration.
int morse_encoder_on_release(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out)
{
    uint32_t press_ms;

    if (!encoder->key_down) {
        return 0;
    }

    // if the time from press to release was longer than the one requird for a dot, then a dash if placed in the output buffer. Else, put a dot.
    press_ms = now_ms - encoder->last_edge_ms;
    if (press_ms < DASH_MIN_DITS * DIT_MS) {
        out[0] = DOT;
    } else {
        out[0] = DASH;
    }
    // set the state of the button back to default.
    encoder->key_down = 0;
    encoder->last_edge_ms = now_ms;
    encoder->gap_stage = 0;
    return 1;
}

// if nothing is happening. regularly send any lingering output buffer contents and monitor for button state changes on each tick.
int morse_encoder_on_tick(morse_encoder_t *encoder, uint32_t now_ms, morse_symbol_t *out)
{
    if (!encoder->started || encoder->key_down) {
        return 0;
    }
    return send_gaps(encoder, now_ms, out);
}
