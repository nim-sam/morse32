# Bluetooth (BLE) output

The receiver board sends every decoded Morse letter over Bluetooth Low Energy
to a phone or computer, where it shows up as running text. It uses the
Nordic UART Service (NUS), so no custom app is needed.

Status: tested on a B-L4S5I-IOT01A with Bluefruit Connect (connect, one letter
per button press, letters queued while disconnected arrive after reconnecting).

## Quick start (phone side)

1. Flash the board. LED1 (PA5) blinks slowly while it advertises.
2. Open **Bluefruit Connect** (iOS/Android), or nRF Toolbox / nRF Connect.
3. Connect to **"Morse"**. LED1 turns solid.
4. Open the **UART** view. Letters appear as they are sent.

## Using it from the decoder

```c
#include "Bluetooth/ble_morse.h"

BLE_Morse_SendLetter('E');   /* from anywhere, including an ISR */
```

`BLE_Morse_SendLetter()` only pushes the letter into a 64-slot ring buffer and
returns immediately. Letters are sent one per notification once a phone is
connected **and** has enabled notifications on the TX characteristic, so
nothing decoded before the phone subscribes is lost. If the buffer is full,
the newest letter is dropped.

The ring buffer is single-producer: call `BLE_Morse_SendLetter()` from one
place (one ISR or one task). Use a critical section or a FreeRTOS queue if
several contexts need to send.

### Main loop

```c
/* USER CODE BEGIN 2 */
BLE_Morse_Init();              /* after MX_GPIO_Init() and MX_SPI3_Init() */
/* USER CODE END 2 */

while (1) {
  /* USER CODE BEGIN 3 */
  BLE_Morse_Process();         /* every pass; keep the loop non-blocking */
}
```

Anything slow in the loop (`HAL_Delay`, blocking display updates) delays BLE
events and sending. The radio link survives on its own because the module
keeps the connection, but events back up.

### FreeRTOS

Define `BLE_MORSE_USE_FREERTOS` and run `BLE_Morse_Task()` as the **only**
task that touches BLE. It calls `BLE_Morse_Init()` itself and then
`BLE_Morse_Process()` every 20 ms or when notified. The driver never reads
SPI inside the interrupt, so no special interrupt priorities are needed for
BLE itself. Use TIM6 (not SysTick) as the HAL timebase, as CubeMX suggests,
because the driver uses `HAL_GetTick()` for timeouts.

## Files

| File | What it does |
|---|---|
| `Core/Src/Bluetooth/bluenrg_ms.c`, `Core/Inc/Bluetooth/bluenrg_ms.h` | Minimal BlueNRG-MS driver: SPI transport, HCI command/event handling, and the ACI commands NUS needs |
| `Core/Src/Bluetooth/ble_morse.c`, `Core/Inc/Bluetooth/ble_morse.h` | NUS service, advertising, connection state, letter queue |
| `Core/Src/main.c` (USER CODE blocks) | Init/process calls, LED status, temporary button test |

The Makefile picks up everything in `Core/Src/Bluetooth/` with a wildcard line
kept outside the CubeMX-generated source list, so regenerating does not drop
it. Headers are included as `"Bluetooth/xxx.h"` relative to `Core/Inc`.

## Hardware

The SPBTLE-RF module (BlueNRG-MS network coprocessor) runs the whole BLE stack.
The STM32 talks to it over SPI3. Pins checked against the board manual (UM2708):

| Signal | Pin | Config |
|---|---|---|
| SPI3 SCK / MISO / MOSI | PC10 / PC11 / PC12 | Master, mode 0, 8-bit, MSB first, /16 = 7.5 MHz |
| BLE_CS | PD13 | Output, idle high |
| BLE_IRQ | PE6 | EXTI rising edge, pull-down, EXTI9_5 priority 5 |
| BLE_RST | PA8 | Output, low at boot (module held in reset until `BLE_Morse_Init()`) |
| WIFI_CS (ISM43362) | PE0 | Output, held high: shares SPI3 |
| SUBGHZ_CS (SPSGRF-915) | PB5 | Output, held high: shares SPI3 |
| USER_BUTTON | PC13 | EXTI falling edge, pull-up (test only) |
| LED1 / LED2 | PA5 / PB14 | Outputs, on when high |

## BLE details

- GAP peripheral, advertises as `Morse` every 100–200 ms, re-advertises after
  every disconnect. The NUS service UUID is in the scan response so UART apps
  can filter for it.
- Public address derived from the chip UID, so several boards don't collide.
- NUS service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`
  - TX `6E400003-...` notify: board to phone, one letter per notification
  - RX `6E400002-...` write: phone to board, currently ignored
- To change the advertised name, edit `DEVICE_NAME` in `ble_morse.c`.

## Why not X-CUBE-BLE1

ST's X-CUBE-BLE1 pack would also work. This project uses its own small driver
because:

- teammates regenerating the `.ioc` don't need the pack installed;
- SPI is read from the loop/task instead of the EXTI interrupt, so the same
  code runs under FreeRTOS without priority juggling;
- it is about 400 lines that can be read and explained in full.

Switching later only replaces `bluenrg_ms.c`; `ble_morse.c` and
`BLE_Morse_SendLetter()` stay the same. Consider the pack if you need pairing
or security, the central role, several connections, or module firmware updates.

### Driver notes

- SPI write: send `{0x0A,0,0,0,0}`; the module answers `0x02` when ready, and
  byte 1 is its free write buffer. Read: send `{0x0B,0,0,0,0}`; bytes 3–4 are
  the number of bytes waiting, clocked out with `0xFF`.
- After a hardware reset the module sends the vendor event
  `EVT_BLUE_HAL_INITIALIZED` (0x0001); `BNRG_Init()` waits up to 1 s for it.
- Commands wait up to 1 s for Command Complete/Status. A status of `0x64`
  from a notification means the module's TX buffers are full; the letter
  stays queued and is retried on the next `BLE_Morse_Process()`.
- The attribute-modified event layout differs between module firmware 6.x and
  7.x; `ble_morse.c` detects which one from the event length.

## Debugging

- **LED1 fast blink**: `BLE_Morse_Init()` failed. Pause and check
  `ble_init_status` (in `main.c`) and `ble_morse_last_error`.
  - `-2` (timeout) at start: no reply from the module. Check SPI3, BLE_CS,
    BLE_IRQ and BLE_RST.
  - A small positive number: the module rejected a command (BLE status code).
- **Connected but no letters**: the phone has not enabled notifications on TX.
  In Bluefruit Connect, open the UART view (it subscribes automatically).

### STM32CubeIDE setup

The project is a Makefile project (CubeMX toolchain = Makefile, kept for
teammates using other IDEs). CubeIDE builds it by running `make`. For the
STM32 debugger to work, the MCU is set in `.cproject` (`STM32L4S5VITx`, board
`B-L4S5I-IOT01A`) and `.project` has the `MCUProjectNature`. CubeIDE doesn't
offer an MCU selector for Makefile projects, which is why these are set by
hand. Create the debug configuration as **STM32 C/C++ Application** (not
"C/C++ Application"), program `build/morse32.elf`, ST-LINK GDB server, SWD.

## Before the final demo

- Replace the button test in `main.c` (`HAL_GPIO_EXTI_Callback`) with one
  `BLE_Morse_SendLetter(letter)` call where the decoder finishes a letter.
- Remove the button/LED pins from the `.ioc` if nothing else uses them.
- Not handled yet: automatic recovery if the module stops responding (only a
  reset restores it), pairing/security, more than one connection.
