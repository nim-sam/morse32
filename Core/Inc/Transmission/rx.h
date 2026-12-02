#ifndef RX_H
#define RX_H

#include "Transmission/common.h"
#include <stdbool.h>

// Calibrates the sensor and creates rx_task, which pushes every received
// symbol to the decoder with morse_decoder_push().
// Call it before any other task or queue is created: calibration needs the
// HAL tick, which FreeRTOS blocks until the scheduler starts once a task or
// queue exists.
void rx_init(void);

#endif
