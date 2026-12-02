# morse32

Morse code over ultrasound between two B-L4S5I-IOT01A boards.

- The **TX board** reads a Morse key, plays a tone while it's held, and sends
  each symbol over an ultrasonic sensor.
- The **RX board** receives the symbols with a second ultrasonic sensor, decodes
  them into letters, prints each word over USB serial and sends each letter to
  a phone over Bluetooth.

## How it works

The key presses are turned into four symbols (`morse_symbol_t` in
`Core/Inc/main.h`):

| Symbol | Meaning | Sent as a gap of |
|---|---|---|
| `DOT` | short press | 165 ms |
| `DASH` | long press | 175 ms |
| `NEXT_CHAR` | end of a letter | 185 ms |
| `SPACE` | end of a word | 195 ms |

Each symbol is sent as the time between two ultrasonic pulses. The end pulse of
one symbol is also the start pulse of the next one, so a fast sequence costs one
pulse per symbol. When the key is idle, the chain stops and the next symbol
starts a new one: a sync pulse, a 228 ms break, then the start pulse. The sync
pulse lines up the receiver so it's listening for the start pulse. Accepted gaps are ±3 ms around each value.

The RX sensor is an HC-SR04 with its transmitter removed. After each trigger it
raises Echo, and lowers it when it hears a burst (or after its own ~135 ms
timeout). The falling edge is the burst's arrival time.

## Build and flash

Plug in the board and run the command for its role. Each one builds the project
and flashes it with `STM32_Programmer_CLI`:

```bash
make rx         # RX board
make tx         # TX board
make loopback   # both sides on one board
```

They set `DEVICE_MODE`, so nothing has to be changed in the code. Plain `make`
and `make flash` use `RX_MODE`, but don't rebuild `main.c` if it was last built
for another mode, so use the commands above.

Connect only the board you want to flash.

| Mode | Runs |
|---|---|
| `TX_MODE` | Transmission (TX) and encoder |
| `RX_MODE` | Transmission (RX), decoder and Bluetooth |
| `LOOPBACK_MODE` | Everything on one board, for testing. Wire both sensors to it and point the TX sensor at the RX sensor. |

## Wiring

All pin macros are in `Core/Inc/main.h`. Board pins are the Arduino header labels,
with the MCU pin in brackets.

### TX board

| Device | Device pin | Board pin |
|---|---|---|
| Ultrasonic sensor (HC-SR04, **receiver removed**) | VCC / GND | 5V / GND |
| | Trig | **D2** (PD14) |
| | Echo | not connected |
| Speaker, through an amplifier or a powered speaker module | Signal / GND | **D7** (PA4, DAC1 OUT1) / GND |

The DAC pin can't drive a bare speaker directly.

### RX board

| Device | Device pin | Board pin |
|---|---|---|
| Ultrasonic sensor (HC-SR04, **transmitter removed**) | VCC / GND | 5V / GND |
| | Trig | **A5** (PC0) |
| | Echo | **D9** (PA15, TIM2 CH1 input capture) |

### On-board, no wiring needed

| Function | MCU pin |
|---|---|
| Morse key: blue user button | PC13 |
| LED2 (green): tone on the TX board, Bluetooth status on the RX board | PB14 |
| USB serial: ST-LINK virtual COM port, USART1, 115200 baud | PB6 / PB7 |
| Bluetooth module (BlueNRG-MS) on SPI3: SCK / MISO / MOSI | PC10 / PC11 / PC12 |
| Bluetooth module: CS / IRQ / RST | PD13 / PE6 / PA8 |
| Wi-Fi and sub-GHz chip selects, held high since they share SPI3 | PE0 / PB5 |

To use an external Morse key, give its pin the CubeMX label `MORSE_KEY`
(GPIO_EXTI, both edges, pull-up, NVIC priority 5).

## Using it

1. Power up the RX board first, while nobody is keying. At boot it measures its
   sensor's no-signal timeout, and stray bursts can upset that measurement. If
   it fails, it prints `[RX] calibration failed` on the serial port.
2. On the phone, open **Bluefruit Connect** (or nRF Toolbox / nRF Connect),
   connect to **"Morse"** and open the **UART** view.
3. Key on the TX board. Letters show up on the phone as they're decoded, and
   each finished word is printed on the RX board's serial port.

Letters wait in a 64-letter queue until the phone has opened the UART view, so
nothing is lost before that.

LED2 on the RX board:

| LED2 | Meaning |
|---|---|
| Slow blink (500 ms) | Advertising, no phone connected |
| Solid on | Phone connected |
| Fast blink (100 ms) | Bluetooth init failed, see `ble_morse_last_error` in the debugger |

## Code

Each subsystem's init function creates its own FreeRTOS tasks. `main.c` only
calls the right init functions for the selected mode.

| Subsystem | Files | Init | Tasks |
|---|---|---|---|
| Transmission | `Core/Src/Transmission/` | `tx_init()`, `rx_init()` | `tx_task`, `rx_task` |
| Encoder | `Core/Src/Encoder/` | `encoder_init()` | `key_task`, `audio_task` |
| Decoder | `Core/Src/Decoder/` | `morse_decoder_init()` | `decoder_task` |
| Bluetooth | `Core/Src/Bluetooth/` | `ble_morse_init()` | `ble_task` |

### TX side

```
key (EXTI) --> key_task --> tx_send() --> tx_task --> TX sensor
                  |
                  +--> audio_task --> speaker + LED2
```

- `key_task` (`encoder.c`) debounces the key and uses `morse_encoder.c` to turn
  press and release times into symbols.
- `audio_task` plays a 1 kHz tone: a sine table played by TIM7 → DAC1 → circular
  DMA (`morse_audio.c`), so the tone takes no CPU time.
- `tx_send()` adds the symbol to a shared buffer. `tx_task` (`tx.c`) sends it,
  taking 165-195 ms per symbol. It sleeps while the next pulse is far away and
  busy-waits the last 3 ms so pulses are on time.
- Call `tx_init()` before `encoder_init()`.

### RX side

```
Echo edge (TIM2 interrupt) --> rx_task --> morse_decoder_push() --> decoder_task --> USART1
                                                                         |
                                                                         +--> ble_morse_send_char() --> ble_task --> phone
```

- The TIM2 interrupt timestamps each Echo edge and wakes `rx_task`.
- In loopback mode, `rx_task` ignores bursts that don't arrive within 3 ms of
  one of the board's own pulses.
- `rx_task` (`rx.c`) triggers the sensor, sleeps until the Echo window ends,
  works out the gap since the previous burst and pushes the symbol to the
  decoder's buffer.
- `decoder_task` (`morse_decoder.c`) takes symbols from that buffer, builds letters,
  sends each one to Bluetooth and prints each word on USART1.
- `ble_task` (`ble_morse.c`) owns the Bluetooth module. It advertises as
  "Morse" with the Nordic UART Service and sends queued letters as notifications.
- Call `rx_init()` before any other init: its calibration needs the HAL tick,
  which FreeRTOS blocks until the scheduler starts once a task or mutex exists.

### Shared data

Tasks exchange data through shared variables. The symbol buffers in `tx.c` and
`morse_decoder.c` are protected by a mutex. Data shared with an interrupt (Echo
times, key edge) uses `volatile` variables, since an interrupt can't wait for a
mutex. The only OS signal is the one from the Echo interrupt that wakes
`rx_task`, so it doesn't have to poll.

### Settings

| Constant | File | Value |
|---|---|---|
| `DIT_MS` | `morse_encoder.h` | 120 ms (~10 words per minute) |
| `DASH_MIN_DITS` | `morse_encoder.h` | 2: a press of 240 ms or more is a dash |
| `CHAR_GAP_DITS` / `WORD_GAP_DITS` | `morse_encoder.h` | 3 / 7 dits of silence |
| `DEBOUNCE_MS` | `encoder.h` | 15 ms |
| `AUDIO_TABLE_LEN` / `AUDIO_AMPLITUDE` | `morse_audio.h` | 48 (1000 Hz) / 2047 (full volume) |
| `DOT_PERIOD_MS`, `SYMBOL_STEP_MS`, `SYMBOL_TOLERANCE_MS` | `Transmission/common.h` | 165 / 10 / 3 ms |
| `DEVICE_NAME` | `ble_morse.c` | "Morse" |

## After "Generate Code" in CubeMX

CubeMX rewrites the Makefile. Check that these lines are still there:

```make
C_SOURCES += $(wildcard Core/Src/Transmission/*.c)
C_SOURCES += $(wildcard Core/Src/Encoder/*.c)
C_SOURCES += $(wildcard Core/Src/Bluetooth/*.c)
DEVICE_MODE = RX_MODE                 # above C_DEFS
-DARM_MATH_CM4                        # in C_DEFS
-DDEVICE_MODE=$(DEVICE_MODE)          # in C_DEFS
-IDrivers/CMSIS/DSP/Include           # in C_INCLUDES
LIBS = -larm_cortexM4lf_math -lc -lm -lnosys
LIBDIR = -LDrivers/CMSIS/DSP/Lib/GCC
flash, rx, tx and loopback targets
```

Settings in `morse32.ioc` the code depends on:
- PC13: GPIO_EXTI13, both edges, label `MORSE_KEY`
- PB14, PC0, PD14: GPIO outputs
- PA15: TIM2 CH1 input capture, both edges. Its interrupt is enabled in a USER
  CODE block of `stm32l4xx_hal_msp.c`, because CubeMX doesn't generate it.
- DAC1: OUT1 on PA4, trigger Timer 7 Trigger Out event, DMA circular, half word
- TIM7: prescaler 0, period 2499, trigger event Update Event
- SPI3 master, mode 0, prescaler 16, for the Bluetooth module
- FreeRTOS CMSIS_V1, timebase TIM6, heap 16384 bytes
- NVIC: EXTI lines and DMA1 channel 1 at priority 5

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| Board stops at startup | `Error_Handler()`: usually the FreeRTOS heap is too small for the tasks |
| `[RX] calibration failed` | Check the RX sensor's 5V, ground and Trig/Echo pins, and that nobody was keying at boot |
| Phone doesn't see "Morse" | The board isn't in RX or loopback mode, or Bluetooth init failed (fast blink). `ble_morse_last_error` of `-1` or `-2` means the module didn't answer on SPI3. |
| Connected but no letters | The UART view isn't open on the phone, or nothing is being decoded: check the serial output |
| Wrong or `?` letters | Missed or extra bursts: check the distance and aim between the sensors |
