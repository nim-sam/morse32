#ifndef MORSE_AUDIO_H
#define MORSE_AUDIO_H

#define AUDIO_SAMPLE_RATE_HZ  48000U
#define AUDIO_TABLE_LEN       48U     // 48000 / 48 = 1000 Hz tone
#define AUDIO_AMPLITUDE       2047U   // max 2047

void morse_audio_init(void);  // after MX_DAC1_Init() and MX_TIM7_Init()
void morse_audio_tone_on(void);
void morse_audio_tone_off(void);

#endif
