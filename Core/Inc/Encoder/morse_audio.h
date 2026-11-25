/**
 * morse_audio.h
 * Speaker feedback: a steady tone on DAC1 OUT1 (PA4, D7) while the key is held.
 *
 * Same speaker wiring as Lab 3 (PA4 -> resistor -> speaker -> GND), but the
 * samples are clocked out by TIM7 + DMA instead of HAL_Delay, so the tone is
 * clean and costs no CPU while it plays.
 */
#ifndef MORSE_AUDIO_H
#define MORSE_AUDIO_H

#define MORSE_AUDIO_SAMPLE_RATE_HZ  48000U  /* TIM7 trigger rate              */
#define MORSE_AUDIO_TABLE_LEN          48U  /* samples per sine period        */
/* Tone = 48000 / 48 = 1000 Hz. Change TABLE_LEN to change the pitch
 * (e.g. 80 -> 600 Hz, 48 -> 1000 Hz). */
#define MORSE_AUDIO_AMPLITUDE        2047U  /* peak, in DAC counts (max 2047) */

/* Builds the sine table with arm_sin_f32 and starts TIM7. Call once,
 * after MX_DAC1_Init() and MX_TIM7_Init(). */
void morse_audio_init(void);

/* Start / stop the tone. Only AudioTask calls these. */
void morse_audio_tone_on(void);
void morse_audio_tone_off(void);

#endif /* MORSE_AUDIO_H */
