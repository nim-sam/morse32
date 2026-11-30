#include "Decoder/morse_decoder.h"
#include "main.h"
#include <string.h>

// Stores the current sequence of dots and dashes.
static char morseBuffer[MORSE_BUFFER_SIZE];
static uint8_t morseIndex = 0;


// Stores decoded ASCII characters.
static char decodedBuffer[DECODED_BUFFER_SIZE];
static uint8_t decodedHead = 0;
static uint8_t decodedTail = 0;


// Convert Morse sequence to ASCII.
static char MorseToASCII(const char *morse)
{
    if (strcmp(morse, ".-") == 0)   return 'A';
    if (strcmp(morse, "-...") == 0) return 'B';
    if (strcmp(morse, "-.-.") == 0) return 'C';
    if (strcmp(morse, "-..") == 0)  return 'D';
    if (strcmp(morse, ".") == 0)    return 'E';
    if (strcmp(morse, "..-.") == 0) return 'F';
    if (strcmp(morse, "--.") == 0)  return 'G';
    if (strcmp(morse, "....") == 0) return 'H';
    if (strcmp(morse, "..") == 0)   return 'I';
    if (strcmp(morse, ".---") == 0) return 'J';
    if (strcmp(morse, "-.-") == 0)  return 'K';
    if (strcmp(morse, ".-..") == 0) return 'L';
    if (strcmp(morse, "--") == 0)   return 'M';
    if (strcmp(morse, "-.") == 0)   return 'N';
    if (strcmp(morse, "---") == 0)  return 'O';
    if (strcmp(morse, ".--.") == 0) return 'P';
    if (strcmp(morse, "--.-") == 0) return 'Q';
    if (strcmp(morse, ".-.") == 0)  return 'R';
    if (strcmp(morse, "...") == 0)  return 'S';
    if (strcmp(morse, "-") == 0)    return 'T';
    if (strcmp(morse, "..-") == 0)  return 'U';
    if (strcmp(morse, "...-") == 0) return 'V';
    if (strcmp(morse, ".--") == 0)  return 'W';
    if (strcmp(morse, "-..-") == 0) return 'X';
    if (strcmp(morse, "-.--") == 0) return 'Y';
    if (strcmp(morse, "--..") == 0) return 'Z';

    return '?';
}


// Check whether the decoded-character buffer is full.
static bool DecodedBuffer_IsFull(void)
{
    uint8_t next = (decodedHead + 1) % DECODED_BUFFER_SIZE;

    return (next == decodedTail);
}


// put a decoded ASCII char into decoded buffer
static bool DecodedBuffer_Push(char character)
{
    if (DecodedBuffer_IsFull())
        return false;

    decodedBuffer[decodedHead] = character;
    decodedHead = (decodedHead + 1) % DECODED_BUFFER_SIZE;

    return true;
}

//Initialize both buffers
void MorseDecoder_Init(void)
{
    morseIndex = 0;
    memset(morseBuffer, 0, sizeof(morseBuffer));

    decodedHead = 0;
    decodedTail = 0;
    memset(decodedBuffer, 0, sizeof(decodedBuffer));
}

//process the morse token when a new morse token came
bool ProcessMorseToken(uint8_t token)
{
    if (token == DOT)
    {
        if (morseIndex < MORSE_BUFFER_SIZE - 1)
        {
            morseBuffer[morseIndex++] = '.';
            return true;
        }

        // Sequence is too long.
        return false;
    }

    else if (token == DASH)
    {
        if (morseIndex < MORSE_BUFFER_SIZE - 1)
        {
            morseBuffer[morseIndex++] = '-';
            return true;
        }

        // Sequence is too long.
        return false;
    }

    else if (token == NEXT_CHAR)
    {
        morseBuffer[morseIndex] = '\0';

        char result = MorseToASCII(morseBuffer);

        // Do not discard the character if the output buffer is full.
        if (!DecodedBuffer_Push(result))
            return false;

        // Character successfully decoded and stored.
        morseIndex = 0;
        memset(morseBuffer, 0, sizeof(morseBuffer));

        return true;
    }

    else if (token == SPACE)
    {
        // Do not discard the space if the output buffer is full.
        if (!DecodedBuffer_Push(' '))
            return false;

        morseIndex = 0;
        memset(morseBuffer, 0, sizeof(morseBuffer));

        return true;
    }

    return false;
}


// Retrieve one decoded character.
bool MorseDecoder_ReadChar(char *character)
{
    if (character == NULL)
        return false;

    if (MorseDecoder_OutputIsEmpty())
        return false;

    *character = decodedBuffer[decodedTail];
    decodedTail = (decodedTail + 1) % DECODED_BUFFER_SIZE;

    return true;
}

//check if decoded buffer contains any character
bool MorseDecoder_OutputIsEmpty(void)
{
    return (decodedHead == decodedTail);
}

//check the number of decoded characters waiting to be retrieved
uint8_t MorseDecoder_OutputCount(void)
{
    if (decodedHead >= decodedTail)
        return decodedHead - decodedTail;

    return DECODED_BUFFER_SIZE - decodedTail + decodedHead;
}

////Clear the decoded character buffer
void MorseDecoder_ClearOutput(void)
{
    decodedHead = 0;
    decodedTail = 0;
    memset(decodedBuffer, 0, sizeof(decodedBuffer));
}
