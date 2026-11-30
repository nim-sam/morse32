#ifndef MORSE_QUEUE_H
#define MORSE_QUEUE_H

#include <stdint.h>
#include <stdbool.h>

#define QUEUE_SIZE 128

typedef struct
{
    volatile uint8_t buffer[QUEUE_SIZE];
    volatile uint8_t head;
    volatile uint8_t tail;

} MorseQueue;

void MorseQueue_Init(MorseQueue *q);

bool MorseQueue_Push(MorseQueue *q, uint8_t token);
bool MorseQueue_Pop(MorseQueue *q, uint8_t *token);
bool MorseQueue_Peek(MorseQueue *q, uint8_t *token);

bool MorseQueue_IsEmpty(MorseQueue *q);
bool MorseQueue_IsFull(MorseQueue *q);

uint8_t MorseQueue_Count(MorseQueue *q);
void MorseQueue_Clear(MorseQueue *q);

void MorseQueue_Process(MorseQueue *q);

#endif
