#include "Decoder/morse_queue.h"
#include "Decoder/morse_decoder.h"
#include "main.h"

//initialize the queue
void MorseQueue_Init(MorseQueue *q)
{
    if (q == NULL)
        return;

    q->head = 0;
    q->tail = 0;
}

//check if the queue is empty
bool MorseQueue_IsEmpty(MorseQueue *q)
{
    if (q == NULL)
        return true;

    return (q->head == q->tail);
}

//check if the queue is full
bool MorseQueue_IsFull(MorseQueue *q)
{
    if (q == NULL)
        return true;

    uint8_t next = (q->head + 1) % QUEUE_SIZE;

    return (next == q->tail);
}

//count how many morse tokens are in the queue
uint8_t MorseQueue_Count(MorseQueue *q)
{
    if (q == NULL)
        return 0;

    if (q->head >= q->tail)
        return q->head - q->tail;

    return QUEUE_SIZE - q->tail + q->head;
}

//check the next token without removing
bool MorseQueue_Peek(MorseQueue *q, uint8_t *token)
{
    if (q == NULL || token == NULL)
        return false;

    if (MorseQueue_IsEmpty(q))
        return false;

    *token = q->buffer[q->tail];

    return true;
}

//retrieves the next token (the oldest)
bool MorseQueue_Pop(MorseQueue *q, uint8_t *token)
{
    if (!MorseQueue_Peek(q, token))
        return false;

    q->tail = (q->tail + 1) % QUEUE_SIZE;

    return true;
}

//check if the queue exist
//check if the token is valid
//check if the queue is full, if it is then process the existing token first
//move the head
//process the token just been put inside
bool MorseQueue_Push(MorseQueue *q, uint8_t token)
{
    if (q == NULL)
        return false;

    // Check whether the token is valid.
    if (token != DOT &&
        token != DASH &&
        token != NEXT_CHAR &&
        token != SPACE)
    {
        return false;
    }

    // If full, try to process pending tokens first.
    if (MorseQueue_IsFull(q))
    {
        MorseQueue_Process(q);

        // If still full, report failure.
        if (MorseQueue_IsFull(q))
            return false;
    }

    // Insert the new token.
    q->buffer[q->head] = token;
    q->head = (q->head + 1) % QUEUE_SIZE;

    // Immediately process pending tokens.
    MorseQueue_Process(q);

    return true;
}

//look at the next token in the queue
//send the token to process
//pop if successfully process
//repeat until the queue is empty
void MorseQueue_Process(MorseQueue *q)
{
    uint8_t token;

    if (q == NULL)
        return;

    while (MorseQueue_Peek(q, &token))
    {
        // Do not remove the token unless the decoder accepts it.
        if (!ProcessMorseToken(token))
            break;

        MorseQueue_Pop(q, &token);
    }
}

//reset the queue
void MorseQueue_Clear(MorseQueue *q)
{
    if (q == NULL)
        return;

    q->head = 0;
    q->tail = 0;
}
