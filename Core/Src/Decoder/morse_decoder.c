#include "main.h"
#include "Transmission/common.h"
#include "Bluetooth/ble_morse.h"
#include "cmsis_os.h"
#include <stdbool.h>
#include <string.h>

#define LETTER_MAX_LEN  8
#define WORD_MAX_LEN    128

#define SYMBOL_BUFFER_SIZE 32

// Received symbols waiting to be decoded, protected by symbol_mutex
static morse_symbol_t symbol_buffer[SYMBOL_BUFFER_SIZE];
static uint8_t symbol_head = 0;
static uint8_t symbol_count = 0;

osMutexDef(symbol_mutex);
static osMutexId symbol_mutex_id;

static void decoder_task(void const *argument);
osThreadDef(decoder_task, decoder_task, osPriorityNormal, 0, 512);

// Dots and dashes of the letter being received, e.g. ".-"
static char letter[LETTER_MAX_LEN];
static uint8_t letter_len = 0;

void morse_decoder_init(void)
{
    symbol_mutex_id = osMutexCreate(osMutex(symbol_mutex));
    if (symbol_mutex_id == NULL) {
        Error_Handler();
    }
    if (osThreadCreate(osThread(decoder_task), NULL) == NULL) {
        Error_Handler();
    }
}

void morse_decoder_push(morse_symbol_t symbol)
{
    osMutexWait(symbol_mutex_id, osWaitForever);
    if (symbol_count < SYMBOL_BUFFER_SIZE) {
        symbol_buffer[(symbol_head + symbol_count) % SYMBOL_BUFFER_SIZE] = symbol;
        symbol_count++;
    }
    osMutexRelease(symbol_mutex_id);
}

// Takes the oldest symbol, returns false if there is none
static bool take_symbol(morse_symbol_t *symbol)
{
    bool found = false;

    osMutexWait(symbol_mutex_id, osWaitForever);
    if (symbol_count > 0) {
        *symbol = symbol_buffer[symbol_head];
        symbol_head = (symbol_head + 1) % SYMBOL_BUFFER_SIZE;
        symbol_count--;
        found = true;
    }
    osMutexRelease(symbol_mutex_id);
    return found;
}

static char morse_to_char(const char *code)
{
    if (strcmp(code, ".-") == 0)   return 'A';
    if (strcmp(code, "-...") == 0) return 'B';
    if (strcmp(code, "-.-.") == 0) return 'C';
    if (strcmp(code, "-..") == 0)  return 'D';
    if (strcmp(code, ".") == 0)    return 'E';
    if (strcmp(code, "..-.") == 0) return 'F';
    if (strcmp(code, "--.") == 0)  return 'G';
    if (strcmp(code, "....") == 0) return 'H';
    if (strcmp(code, "..") == 0)   return 'I';
    if (strcmp(code, ".---") == 0) return 'J';
    if (strcmp(code, "-.-") == 0)  return 'K';
    if (strcmp(code, ".-..") == 0) return 'L';
    if (strcmp(code, "--") == 0)   return 'M';
    if (strcmp(code, "-.") == 0)   return 'N';
    if (strcmp(code, "---") == 0)  return 'O';
    if (strcmp(code, ".--.") == 0) return 'P';
    if (strcmp(code, "--.-") == 0) return 'Q';
    if (strcmp(code, ".-.") == 0)  return 'R';
    if (strcmp(code, "...") == 0)  return 'S';
    if (strcmp(code, "-") == 0)    return 'T';
    if (strcmp(code, "..-") == 0)  return 'U';
    if (strcmp(code, "...-") == 0) return 'V';
    if (strcmp(code, ".--") == 0)  return 'W';
    if (strcmp(code, "-..-") == 0) return 'X';
    if (strcmp(code, "-.--") == 0) return 'Y';
    if (strcmp(code, "--..") == 0) return 'Z';
    return '?';
}

// Returns the finished character, or 0 if the letter isn't finished yet
static char decode(morse_symbol_t symbol)
{
    char c = 0;

    if (symbol == DOT || symbol == DASH) {
        // Extra marks beyond the longest letter are dropped; the letter
        // then decodes as '?'
        if (letter_len < LETTER_MAX_LEN - 1) {
            if (symbol == DOT) {
                letter[letter_len] = '.';
            } else {
                letter[letter_len] = '-';
            }
            letter_len++;
        }
        return 0;
    }

    if (symbol == NEXT_CHAR) {
        letter[letter_len] = '\0';
        c = morse_to_char(letter);
    } else if (symbol == SPACE) {
        c = ' ';
    }
    letter_len = 0;
    memset(letter, 0, sizeof(letter));
    return c;
}

static void decoder_task(void const *argument)
{
    morse_symbol_t symbol;
    char c;
    char word[WORD_MAX_LEN];
    uint8_t word_len = 0;

    for (;;) {
        if (!take_symbol(&symbol)) {
            osDelay(1);
            continue;
        }

        log_symbol('R', symbol);
        c = decode(symbol);
        if (c == 0) {
            continue;
        }

        ble_morse_send_char(c);

        if (c != ' ') {
            if (word_len < WORD_MAX_LEN - 1) {
                word[word_len] = c;
                word_len++;
            }
        } else if (word_len > 0) {
            HAL_UART_Transmit(&huart1, (uint8_t *)word, word_len, HAL_MAX_DELAY);
            HAL_UART_Transmit(&huart1, (uint8_t *)"\r\n", 2, HAL_MAX_DELAY);
            word_len = 0;
        }
    }
}
