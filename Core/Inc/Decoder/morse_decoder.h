#ifndef MORSE_DECODER_H
#define MORSE_DECODER_H

#include <stdint.h>
#include <stdbool.h>
#define DOT      0
#define DASH     1
#define NEXT_CHAR 2
#define SPACE    3
#define MORSE_BUFFER_SIZE 8 //Morse token buffer of 1 character
#define DECODED_BUFFER_SIZE 128 //ASCII chars decoded

void MorseDecoder_Init(void);

bool ProcessMorseToken(uint8_t token);

// Read one decoded character from the output buffer.
bool MorseDecoder_ReadChar(char *character);

bool MorseDecoder_OutputIsEmpty(void);
uint8_t MorseDecoder_OutputCount(void);
void MorseDecoder_ClearOutput(void);

#endif
