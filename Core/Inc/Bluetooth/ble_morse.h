/**
  * BLE output for decoded Morse letters over the Nordic UART Service (NUS).
  * Phone apps: Bluefruit Connect (UART), nRF Toolbox (UART), nRF Connect.
  *
  * Main loop:  BLE_Morse_Init() once, BLE_Morse_Process() every pass.
  * FreeRTOS:   run BLE_Morse_Task() as the only task that touches BLE.
  * Decoder:    BLE_Morse_SendLetter(c) from anywhere, including an ISR.
  */
#ifndef BLE_MORSE_H
#define BLE_MORSE_H

#include <stdint.h>

int     BLE_Morse_Init(void);          /* after GPIO/SPI3 init; 0 = ok */
void    BLE_Morse_Process(void);       /* every pass of while(1) */
void    BLE_Morse_SendLetter(char c);  /* ISR-safe, single producer */
uint8_t BLE_Morse_IsConnected(void);
uint8_t BLE_Morse_IsSubscribed(void);  /* phone enabled notifications */

#ifdef BLE_MORSE_USE_FREERTOS
void    BLE_Morse_Task(void const *arg);  /* CMSIS-RTOS v1 thread signature */
#endif

#endif /* BLE_MORSE_H */
