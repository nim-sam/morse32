#include "Encoder/encoder.h"
#include "Encoder/morse_encoder.h"
#include "Encoder/morse_audio.h"
#include "Transmission/tx.h"
#include "main.h"
#include "cmsis_os.h"

// TX board tasks:
//   key_task:   reads the Morse key and turns presses into symbols for tx_send()
//   audio_task: plays the tone while the key is held

#define AUDIO_OFF 0
#define AUDIO_ON  1

osMessageQDef(key_edge_queue, 16, uint32_t);  // edge times from the key interrupt
osMessageQDef(audio_queue, 8, uint32_t);      // AUDIO_ON / AUDIO_OFF

static osMessageQId key_edge_queue_id = NULL;
static osMessageQId audio_queue_id = NULL;

static void key_task(void const *argument);
static void audio_task(void const *argument);

osThreadDef(key_task, key_task, osPriorityAboveNormal, 0, 256);
osThreadDef(audio_task, audio_task, osPriorityHigh, 0, 128);

// The key pulls the pin low when pressed
static uint8_t key_is_down(void)
{
    return HAL_GPIO_ReadPin(MORSE_KEY_GPIO_Port, MORSE_KEY_Pin) == GPIO_PIN_RESET;
}

void encoder_init(void)
{
    morse_audio_init();

    key_edge_queue_id = osMessageCreate(osMessageQ(key_edge_queue), NULL);
    audio_queue_id = osMessageCreate(osMessageQ(audio_queue), NULL);
    if (key_edge_queue_id == NULL || audio_queue_id == NULL) {
        Error_Handler();
    }

    if (osThreadCreate(osThread(key_task), NULL) == NULL ||
        osThreadCreate(osThread(audio_task), NULL) == NULL) {
        Error_Handler();
    }
}

void encoder_key_isr(uint16_t gpio_pin)
{
    if (gpio_pin != MORSE_KEY_Pin || key_edge_queue_id == NULL) {
        return;
    }
    osMessagePut(key_edge_queue_id, HAL_GetTick(), 0);
}

static void queue_symbols(morse_symbol_t *symbols, int count)
{
    for (int i = 0; i < count; i++) {
        tx_send(symbols[i]);
        log_symbol('T', symbols[i]);
    }
}

static void key_task(void const *argument)
{
    morse_encoder_t encoder;
    morse_symbol_t symbols[ENCODER_MAX_OUT];
    uint8_t key_down = key_is_down();
    uint8_t level;
    uint32_t wait_ms;
    uint32_t edge_ms;
    osEvent event;
    int count;

    morse_encoder_init(&encoder);

    for (;;) {
        // Sleep until the next key edge, or until a gap symbol is due
        wait_ms = morse_encoder_ms_until_deadline(&encoder, HAL_GetTick());
        if (wait_ms == NO_DEADLINE) {
            wait_ms = osWaitForever;
        }
        event = osMessageGet(key_edge_queue_id, wait_ms);

        if (event.status != osEventMessage) {
            count = morse_encoder_on_tick(&encoder, HAL_GetTick(), symbols);
            queue_symbols(symbols, count);
            continue;
        }

        // Debounce: wait, drop the extra edges, then read the pin.
        // The time of the first edge is kept.
        edge_ms = event.value.v;
        osDelay(DEBOUNCE_MS);
        while (osMessageGet(key_edge_queue_id, 0).status == osEventMessage) {
        }
        level = key_is_down();
        if (level == key_down) {
            continue;
        }
        key_down = level;

        if (key_down) {
            osMessagePut(audio_queue_id, AUDIO_ON, 0);
            count = morse_encoder_on_press(&encoder, edge_ms, symbols);
        } else {
            osMessagePut(audio_queue_id, AUDIO_OFF, 0);
            count = morse_encoder_on_release(&encoder, edge_ms, symbols);
        }
        queue_symbols(symbols, count);
    }
}

static void audio_task(void const *argument)
{
    osEvent event;

    for (;;) {
        event = osMessageGet(audio_queue_id, osWaitForever);
        if (event.status != osEventMessage) {
            continue;
        }
        if (event.value.v == AUDIO_ON) {
            morse_audio_tone_on();
            HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_SET);
        } else {
            morse_audio_tone_off();
            HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_RESET);
        }
    }
}
