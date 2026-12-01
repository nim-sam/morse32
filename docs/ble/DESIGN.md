# BLE output: design

Why the BLE output is built the way it is. For how to use it, see
[README.md](README.md).

## Overview

```
 decoder (ISR or task)
        │  BLE_Morse_SendLetter(c)
        ▼
 ┌──────────────── ble_morse.c ────────────────┐
 │ 64-letter ring buffer                        │
 │ GAP peripheral "Morse", NUS service          │
 │ connection / subscription state              │
 └──────────────────────┬──────────────────────┘
        BLE_Morse_Process() from the loop or BLE task
 ┌──────────────── bluenrg_ms.c ───────────────┐
 │ SPI framing, HCI commands and events,        │
 │ the few ACI commands NUS needs               │
 └──────────────────────┬──────────────────────┘
                        │ SPI3 + CS / IRQ / RST
               SPBTLE-RF (BlueNRG-MS)
               runs the whole BLE stack
                        │ radio
                  phone UART app
```

The module is a network coprocessor: it holds the BLE stack, the connection
and the GATT database. The STM32 only sends commands and reacts to events, so
the firmware side stays small.

The two layers split responsibilities. `bluenrg_ms.c` knows the module and
nothing about Morse. `ble_morse.c` knows the service and the queue and nothing
about SPI.

## Decisions

### Nordic UART Service instead of a custom GATT service
- **Why:** free, polished phone apps (Bluefruit Connect, nRF Toolbox) already
  show NUS as a text terminal, so nobody has to write a phone app for the demo.
- **Cost:** the UUIDs are Nordic's convention, not an official Bluetooth SIG
  profile. That doesn't matter here.

### Own driver instead of ST's X-CUBE-BLE1 pack
- **Why:**
  - Teammates regenerating the `.ioc` don't need the pack installed, and the
    Makefile build doesn't depend on it.
  - The pack reads SPI inside the EXTI interrupt. Under FreeRTOS that forces
    interrupt-priority and locking work. This driver reads from one task.
  - It is about 400 lines that can be read and explained in full, which
    suits a course project.
- **Cost:** no pairing/security, no central role, one connection, no module
  firmware update. Use the pack if any of those become needed.
- **Way out:** only `bluenrg_ms.c` would change. `ble_morse.c` and the public
  API stay the same.

### SPI is only touched from one context, never from an ISR
- `BLE_Morse_Process()` polls the BLE_IRQ pin level and reads events while it
  is high. The EXTI interrupt is optional and only wakes the FreeRTOS task
  early.
- **Why:** SPI3 and the driver's static buffers have exactly one owner, so
  there are no locks and no ISR-vs-task races. The same code runs unchanged in
  the test main loop and in the final FreeRTOS task.
- **Cost:** up to 20 ms latency in the task without the early wake-up.
  That is negligible next to Morse timing.

### Lock-free ring buffer with one producer
- `SendLetter` only writes the head and `Process` only writes the tail, so
  neither needs to disable interrupts. That makes `SendLetter` safe to call from
  the decoder's ISR at any priority, with no FreeRTOS calls.
- **Cost:** only one producer. Several producers need a critical section
  around the call (README, "One producer only").
- **Full queue drops the newest letter.** Blocking the decoder is not an
  option inside an ISR, and the oldest letters are the start of the message.
  64 letters is well over a minute of normal keying, so it only fills if no
  phone connects for a long time.

### Send only once the phone has subscribed
- Letters wait until a phone is connected **and** has enabled notifications
  on TX. A notification sent before that never reaches the phone.
- **Why:** the user can start keying before opening the app without losing
  the first letters.

### One letter per notification
- Simplest framing, and the phone app shows each letter as soon as it
  arrives. Morse speed (a few letters per second) is far below BLE throughput.
- If the module's buffers are full (status `0x64`), the letter stays queued
  and is retried on the next `Process` call.

### Address derived from the chip UID
- Several boards in the same lab would otherwise advertise the same
  default address, and phones would mix them up.

### Build integration outside generated code
- The Makefile adds `Core/Src/Bluetooth/*.c` with a wildcard line outside the
  CubeMX-generated source list, and all calls in `main.c` sit in USER CODE
  blocks. Regenerating the project keeps BLE intact.

## Driver protocol notes

Reference for reading or extending `bluenrg_ms.c`:

- **SPI write:** send header `{0x0A,0,0,0,0}`. The module answers `0x02` in
  byte 0 when ready, and byte 1 is its free write buffer size. Then send the
  HCI packet.
- **SPI read:** send `{0x0B,0,0,0,0}`. Bytes 3–4 of the answer are the
  number of bytes waiting, clocked out with `0xFF`.
- **Startup:** after the hardware reset the module sends the vendor event
  `EVT_BLUE_HAL_INITIALIZED` (0x0001). `BNRG_Init()` waits up to 1 s for it.
- **Commands** wait up to 1 s for Command Complete/Status. Errors:
  `-1` transport (module never ready), `-2` timeout, `-3` bad parameter,
  otherwise the module's BLE status code.
- **Firmware versions:** the attribute-modified event layout differs between
  module firmware 6.x and 7.x (7.x adds a 2-byte offset). `ble_morse.c` tells
  them apart by the event length.

## Limitations

- No automatic recovery if the module stops responding; only a reset
  restores it.
- In the FreeRTOS setup, `BLE_Morse_Task()` does not stop on an init failure.
  The failure is only visible in `ble_morse_last_error`.
- Writes from the phone (RX characteristic) are accepted and ignored.
- No pairing or encryption; anyone nearby can connect and read the letters.
