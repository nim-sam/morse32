/**
 * encoder_tasks.c
 * Encoding subsystem (TX board): three FreeRTOS tasks joined by queues.
 *
 *   KeyTask   (press classification) - debounces the Morse key, turns press
 *             and release times into DOT / DASH / NEXTCHAR / WORDSPACE with
 *             morse_encoder.c, and tells AudioTask when to beep.
 *   AudioTask (speaker feedback)     - starts and stops the DAC tone.
 *   TxTask    (handoff)              - passes symbols, in order, to the
 *             transmission subsystem's us_send(). us_send may block while
 *             it pulses the ultrasonic sensor; the queue absorbs that, so
 *             the key is never missed and the tone never lags.
 *
 * Uses the CMSIS-RTOS v1 API (osMessageQDef / osThreadDef), as in Lab 4.
 */
#include "Encoder/encoder_tasks.h"
#include "main.h"
#include "cmsis_os.h"
#include "Encoder/morse_types.h"
#include "Encoder/morse_encoder.h"
#include "Encoder/morse_audio.h"

/* CubeMX writes these into main.h when the key's pin has the user label
 * MORSE_KEY (see ENCODER_README.md, CubeMX step 1). */
#ifndef MORSE_KEY_Pin
#error "Give the Morse key's GPIO pin the user label MORSE_KEY in CubeMX."
#endif

/* ---- Queues --------------------------------------------------------------
 * CMSIS-RTOS v1 queues */
osMessageQDef(keyEdgeQ, 16, uint32_t);   /* ISR -> KeyTask: edge timestamps  */
osMessageQDef(audioCmdQ, 8, uint32_t);   /* KeyTask -> AudioTask: on / off   */
osMessageQDef(txSymbolQ, 64, uint32_t);  /* KeyTask -> TxTask: Morse symbols */

static osMessageQId keyEdgeQHandle  = NULL;
static osMessageQId audioCmdQHandle = NULL;
static osMessageQId txSymbolQHandle = NULL;

enum { AUDIO_OFF = 0, AUDIO_ON = 1 };

volatile uint32_t encoder_dropped_symbols = 0;

/* ---- Tasks ---------------------------------------------------------------*/
static void KeyTask(void const *argument);
static void AudioTask(void const *argument);
static void TxTask(void const *argument);

osThreadDef(keyTask,   KeyTask,   osPriorityAboveNormal, 0, 256);
osThreadDef(audioTask, AudioTask, osPriorityHigh,        0, 128);
osThreadDef(txTask,    TxTask,    osPriorityNormal,      0, 256);

/* LED2 (green, PB14) lights while the tone plays */
#define FEEDBACK_LED_PORT  GPIOB
#define FEEDBACK_LED_PIN   GPIO_PIN_14 

/* Active-low key: a pull-up holds the pin high, pressing connects it to GND.
 * TEMPORARY: the key is the blue user button (PC13, which has its own pull-up
 * on the board). See HAL_GPIO_EXTI_Callback in main.c to move it. */
static uint8_t key_is_down(void)
{
    return HAL_GPIO_ReadPin(MORSE_KEY_GPIO_Port, MORSE_KEY_Pin) == GPIO_PIN_RESET;
}

void Encoder_Init(void)
{
    morse_audio_init();

    keyEdgeQHandle  = osMessageCreate(osMessageQ(keyEdgeQ), NULL);
    audioCmdQHandle = osMessageCreate(osMessageQ(audioCmdQ), NULL);
    txSymbolQHandle = osMessageCreate(osMessageQ(txSymbolQ), NULL);

    if (keyEdgeQHandle == NULL || audioCmdQHandle == NULL || txSymbolQHandle == NULL ||
        osThreadCreate(osThread(keyTask), NULL)   == NULL ||
        osThreadCreate(osThread(audioTask), NULL) == NULL ||
        osThreadCreate(osThread(txTask), NULL)    == NULL) {
        Error_Handler();   /* usually: FreeRTOS heap too small (configTOTAL_HEAP_SIZE) */
    }
}

/* Interrupt context: only record WHEN the edge happened and wake KeyTask.
 * Debouncing and classification happen in the task, not here.
 * osMessagePut with timeout 0 is safe in an ISR (CMSIS v1 detects it). */
void Encoder_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin != MORSE_KEY_Pin || keyEdgeQHandle == NULL) {
        return;
    }
    osMessagePut(keyEdgeQHandle, HAL_GetTick(), 0);
}

static void send_symbols(const morse_symbol_t *out, int n)
{
    for (int i = 0; i < n; i++) {
        if (osMessagePut(txSymbolQHandle, (uint32_t)out[i], 0) != osOK) {
            encoder_dropped_symbols++;
        }
    }
}

static void KeyTask(void const *argument)
{
    morse_encoder_t enc;
    morse_symbol_t out[MORSE_MAX_OUT];
    uint8_t key_down = key_is_down();
    (void)argument;

    morse_encoder_init(&enc, MORSE_DIT_MS_DEFAULT, MORSE_ADAPTIVE_DIT);

    for (;;) {
        /* Sleep until the next key edge, or until the current gap becomes
         * long enough to send NEXTCHAR / WORDSPACE, whichever comes first. */
        uint32_t wait = morse_encoder_ms_until_deadline(&enc, HAL_GetTick());
        osEvent ev = osMessageGet(keyEdgeQHandle,
                                  (wait == MORSE_NO_DEADLINE) ? osWaitForever : wait);

        if (ev.status != osEventMessage) {
            /* Gap timeout (osEventTimeout, or osOK when wait was 0). */
            send_symbols(out, morse_encoder_on_tick(&enc, HAL_GetTick(), out));
            continue;
        }

        /* Debounce: the contacts bounce for a few ms after an edge. Wait for
         * them to settle, throw away the extra edges, then read the pin.
         * The time of the FIRST edge is kept, as it's when the user acted. */
        uint32_t t_edge = ev.value.v;
        osDelay(MORSE_DEBOUNCE_MS);
        while (osMessageGet(keyEdgeQHandle, 0).status == osEventMessage) {
        }
        uint8_t level = key_is_down();
        if (level == key_down) {
            continue;   /* a glitch shorter than the debounce time */
        }
        key_down = level;

        if (key_down) {
            osMessagePut(audioCmdQHandle, AUDIO_ON, 0);
            send_symbols(out, morse_encoder_on_press(&enc, t_edge, out));
        } else {
            osMessagePut(audioCmdQHandle, AUDIO_OFF, 0);
            send_symbols(out, morse_encoder_on_release(&enc, t_edge, out));
        }
    }
}

static void AudioTask(void const *argument)
{
    (void)argument;
    for (;;) {
        osEvent ev = osMessageGet(audioCmdQHandle, osWaitForever);
        if (ev.status != osEventMessage) {
            continue;
        }
        if (ev.value.v == AUDIO_ON) {
            morse_audio_tone_on();
            HAL_GPIO_WritePin(FEEDBACK_LED_PORT, FEEDBACK_LED_PIN, GPIO_PIN_SET);
        } else {
            morse_audio_tone_off();
            HAL_GPIO_WritePin(FEEDBACK_LED_PORT, FEEDBACK_LED_PIN, GPIO_PIN_RESET);
        }
    }
}

static void TxTask(void const *argument)
{
    (void)argument;
    for (;;) {
        osEvent ev = osMessageGet(txSymbolQHandle, osWaitForever);
        if (ev.status == osEventMessage) {
            us_send((char)ev.value.v);
        }
    }
}

/* ---- Stand-in for the transmission subsystem ------------------------------
 * Until Nadeem's us_send() is in the project, this prints each symbol over
 * USART1 (ST-LINK virtual COM port, 115200 baud), e.g. ".../---/.../ ".
 * __weak: as soon as his real us_send() is compiled in, it replaces this
 * one automatically, with no change needed here. */
__weak void us_send(char c)
{
    extern UART_HandleTypeDef huart1;
    HAL_UART_Transmit(&huart1, (uint8_t *)&c, 1, 10);
    if (c == MORSE_WORDSPACE) {
        HAL_UART_Transmit(&huart1, (uint8_t *)"\r\n", 2, 10);
    }
}
