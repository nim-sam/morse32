#ifndef BLE_MORSE_H
#define BLE_MORSE_H

// Sends decoded letters to a phone over BLE (Nordic UART Service).
// Phone apps: Bluefruit Connect, nRF Toolbox or nRF Connect, UART view.

void ble_morse_init(void);         // creates ble_task, the only task that talks to the module
void ble_morse_send_char(char c);  // queues a letter, only call it from one task

#endif
