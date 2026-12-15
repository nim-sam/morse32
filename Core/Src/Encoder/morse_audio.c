#include "Encoder/morse_audio.h"
#include "main.h"
#include "arm_math.h"

// TIM7 triggers the DAC at AUDIO_SAMPLE_RATE_HZ and the DMA feeds it one
// sine period in a loop, so playing the tone takes no CPU time.

extern DAC_HandleTypeDef hdac1;
extern TIM_HandleTypeDef htim7;

#define DAC_MID 2048.0f

static uint16_t sine_table[AUDIO_TABLE_LEN];
static uint8_t tone_playing = 0;

void morse_audio_init(void)
{
    uint32_t pclk1;
    uint32_t timer_clock;

    // 48 entry sine table created with arm_sin_f32, similar to lab 3 
    for (uint32_t i = 0; i < AUDIO_TABLE_LEN; i++) {
        float32_t angle = 2.0f * PI * i / AUDIO_TABLE_LEN;
        sine_table[i] = (uint16_t)(DAC_MID + AUDIO_AMPLITUDE * arm_sin_f32(angle) + 0.5f);
    }

    // APB1 timers run at 2 x PCLK1 when the APB1 prescaler isn't 1
    pclk1 = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1_2) == 0) {
        timer_clock = pclk1;
    } else {
        timer_clock = 2 * pclk1;
    }
    __HAL_TIM_SET_AUTORELOAD(&htim7, timer_clock / AUDIO_SAMPLE_RATE_HZ - 1);

    if (HAL_TIM_Base_Start(&htim7) != HAL_OK) {
        Error_Handler();
    }
}

void morse_audio_tone_on(void)
{
    if (tone_playing) {
        return;
    }
    // if the tone has been set to be audible, check if DMA is ok, else throw error
    if (HAL_DAC_Start_DMA(&hdac1, DAC_CHANNEL_1, (uint32_t *)sine_table,
                          AUDIO_TABLE_LEN, DAC_ALIGN_12B_R) != HAL_OK) {
        Error_Handler();
    }
    tone_playing = 1;
}

void morse_audio_tone_off(void)
{
    if (!tone_playing) {
        return;
    }
    HAL_DAC_Stop_DMA(&hdac1, DAC_CHANNEL_1);
    tone_playing = 0;
}
