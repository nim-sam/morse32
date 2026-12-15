#include "Encoder/encoder.h"
#include "Encoder/morse_encoder.h"
#include "Encoder/morse_audio.h"
#include "Transmission/tx.h"
#include "main.h"
#include "cmsis_os.h"

// TX board tasks:
//   key_task:   reads the Morse key and turns presses into symbols for tx_send()
//   audio_task: plays the tone while the key is held

// Set by the key interrupt, cleared by key_task (an interrupt can't use a mutex)
static volatile uint8_t key_edge_pending = 0;
static volatile uint32_t key_edge_ms;

// Set by key_task, read by audio_task
static volatile uint8_t tone_requested = 0;

static void key_task(void const *argument);
static void audio_task(void const *argument);

osThreadDef(key_task, key_task, osPriorityAboveNormal, 0, 256);
osThreadDef(audio_task, audio_task, osPriorityHigh, 0, 128);

// The key pulls the pin low when pressed
static uint8_t key_is_down(void)
{
    return HAL_GPIO_ReadPin(MORSE_KEY_GPIO_Port, MORSE_KEY_Pin) == GPIO_PIN_RESET;
}

// initializes our speaker as well as RTOS
void encoder_init(void)
{
    morse_audio_init();

    if (osThreadCreate(osThread(key_task), NULL) == NULL ||
        osThreadCreate(osThread(audio_task), NULL) == NULL) {
        Error_Handler();
    }
}

// Keeps the time of the first edge, the others are contact bounce
// this interrupt keeps track of the time that the edge was detected in order to account for debouncing.
void encoder_key_isr(uint16_t gpio_pin)
{
    if (gpio_pin == MORSE_KEY_Pin && !key_edge_pending) {
        key_edge_ms = HAL_GetTick();
        // alerts subsystem that there is a key edge that needs to be handled
        key_edge_pending = 1;
    }
}

// used to send encoded info to the transmission subsystem (TX US sensor)
static void send_symbols(morse_symbol_t *symbols, int count)
{
    // buffer is sent 
    for (int i = 0; i < count; i++) {
        tx_send(symbols[i]);
        log_symbol('T', symbols[i]);
    }
}

// key task that handles handing off encoded symbols to TX sensor, and 
static void key_task(void const *argument)
{
    morse_encoder_t encoder;
    morse_symbol_t symbols[ENCODER_MAX_OUT];
    uint8_t key_down = key_is_down();
    uint8_t level;
    uint32_t edge_ms;
    int count;

    morse_encoder_init(&encoder);

    for (;;) {
        osDelay(1);

        if (!key_edge_pending) {
            // No key edge: send NEXT_CHAR or SPACE if the silence is long enough
            count = morse_encoder_on_tick(&encoder, HAL_GetTick(), symbols);
            send_symbols(symbols, count);
            continue;
        }

        // Debounce: wait for the contacts to settle, then read the pin
        edge_ms = key_edge_ms;
        osDelay(DEBOUNCE_MS);
        key_edge_pending = 0;
        level = key_is_down();
        // checks if the previous button state is the same, if so, it may be debouncing error and so not used.
        if (level == key_down) {
            continue;
        }
        key_down = level;

        // if the key edge was not a debouncing error, register input
        if (key_down) {
            tone_requested = 1;
            count = morse_encoder_on_press(&encoder, edge_ms, symbols);
        } else {
            tone_requested = 0;
            count = morse_encoder_on_release(&encoder, edge_ms, symbols);
        }
        send_symbols(symbols, count);
    }
}

static void audio_task(void const *argument)
{
    uint8_t tone_on = 0;

    for (;;) {
        osDelay(1);
        // toggles the sound of the speaker if it changes.
        if (tone_requested == tone_on) {
            continue;
        }
        tone_on = !tone_on;

        // the audio task also handles the LED pin on our board that lights up when the button is pressed.
        if (tone_on) {
            morse_audio_tone_on();
            HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_SET);
        } else {
            morse_audio_tone_off();
            HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_RESET);
        }
    }
}
