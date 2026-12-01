# Encoder subsystem (David)

The button goes in, Morse symbols come out to `us_send()`, and the speaker
gives live feedback.

```
Blue button (EXTI) --keyEdgeQ--> KeyTask --audioCmdQ--> AudioTask --> tone on PA4 (D7) + LED2
                                    |
                                    +--txSymbolQ--> TxTask --> us_send(c)   (Transmission)
```

| File | What it does |
|---|---|
| `Core/Inc/Encoder/morse_types.h` | **Shared.** The 4 symbol types and the `us_send(char)` declaration |
| `Core/Inc/Encoder/morse_encoder.h`, `Core/Src/Encoder/morse_encoder.c` | Press classification: press/pause lengths → symbols. Plain C, no HAL |
| `Core/Inc/Encoder/morse_audio.h`, `Core/Src/Encoder/morse_audio.c` | Tone: `arm_sin_f32` sine table, played by TIM7 → DAC1 OUT1 → circular DMA |
| `Core/Inc/Encoder/encoder_tasks.h`, `Core/Src/Encoder/encoder_tasks.c` | KeyTask, AudioTask, TxTask, their queues, the EXTI hook |
| `Core/Src/Encoder/encoder_link.c` | `us_send()`: the handoff to Transmission's `tx_send_symbol()` |

## Interface for Transmission (Nadeem) and Decoding (Alex)

```c
#include "Encoder/morse_types.h"

MORSE_DOT       = '.'
MORSE_DASH      = '-'
MORSE_NEXTCHAR  = '/'   // letter finished
MORSE_WORDSPACE = ' '   // word finished

void us_send(char c);   // Transmission implements it; the encoder calls it
```

1. Nothing is sent before the first button press.
2. The dots and dashes of a letter arrive back to back. The gap inside a letter is not a symbol.
3. `NEXTCHAR` ends every letter, sent after a 3-dit pause (360 ms).
4. `WORDSPACE` always comes right after a `NEXTCHAR`, after a 7-dit pause (840 ms).
5. After a `WORDSPACE`, nothing is sent until the next press: an idle key sends nothing.
6. `us_send()` is called from one task (TxTask), in order, and **may block**: a 64-symbol queue absorbs it.
7. `us_send()` is in `encoder_link.c` and only *uses* the Transmission API. It does one of three things:

| Build | `us_send()` |
|---|---|
| No Transmission files | prints the symbol on USART1 (`.../---/.../ `) |
| Transmission present, its self-test sending (`MORSE_SELFTEST` not 0, the default) | drops the symbol: only one task may call `tx_send_symbol()` |
| Transmission present, `-DMORSE_SELFTEST=0` | maps `. - / space` to `DOT DASH NEXT_CHAR SPACE` and calls `tx_send_symbol()` (blocks 165-195 ms; the 64-symbol queue absorbs it), printing `TX DOT` etc. |

Build the encoder-driven version with:

```bash
make C_DEFS="-DUSE_HAL_DRIVER -DSTM32L4S5xx -DARM_MATH_CM4 -DMORSE_SELFTEST=0"
```

## How it fits into morse32 (merge notes)

- **FreeRTOS (CMSIS_V1) added**, with the same version and config as Lab 4. The HAL timebase
  moved from SysTick to **TIM6**, because FreeRTOS owns SysTick. `SVC_Handler`, `PendSV_Handler`
  and `SysTick_Handler` now come from FreeRTOS (`FreeRTOSConfig.h` maps them).
- **The tone uses TIM7, not TIM2**: TIM2 is the transmission subsystem's input capture (PA15).
- **The TIM6/DAC shared interrupt** also calls `HAL_DAC_IRQHandler`, so a DAC underrun can't
  lock up the timebase interrupt.
- **Pins:** PC13 = Morse key (blue button, temporary), PA4 = speaker (DAC1 OUT1), PB14 = LED2.
  Transmission keeps PB0, PD14 and PA15.
- **`main.c`:** the Transmission includes and calls are wrapped in `#if MORSE_HAVE_TRANSMISSION`,
  which turns on by itself once `Core/Inc/Transmission/common.h` exists. So the project builds
  before those files are pushed and is unchanged after.
- **FreeRTOS heap: 16384 bytes** (`FREERTOS.configTOTAL_HEAP_SIZE` in the `.ioc`, so CubeMX keeps
  it). At CubeMX's default of 3000, `defaultTask` + `UART_print` leave no room and
  `Encoder_Init()` stops the board in `Error_Handler()` at startup. All tasks use ~8.4 KB.

## Build

`make` (the team Makefile). The Makefile picks up `Core/Src/Encoder/*.c` with a wildcard, plus
FreeRTOS, the DAC drivers and CMSIS-DSP (`-DARM_MATH_CM4`, `Drivers/CMSIS/DSP/Include`,
`-larm_cortexM4lf_math`).

**After any "Generate Code" in CubeMX:** with the Makefile toolchain, CubeMX rewrites the
Makefile. Check that these lines are still there; re-add them if not:

```make
C_SOURCES += $(wildcard Core/Src/Transmission/*.c)
C_SOURCES += $(wildcard Core/Src/Encoder/*.c)
-DARM_MATH_CM4                        # in C_DEFS
-IDrivers/CMSIS/DSP/Include           # in C_INCLUDES
LIBS = -larm_cortexM4lf_math -lc -lm -lnosys
LIBDIR = -LDrivers/CMSIS/DSP/Lib/GCC
```

**Before the first "Generate Code", open `morse32.ioc` and check** (it was edited by hand):
- PC13: GPIO_EXTI13, rising/falling edge, label `MORSE_KEY`
- PB14: GPIO_Output
- DAC1: OUT1 connected to external pin (PA4), trigger **Timer 7 Trigger Out event**
- DAC1 → DMA: DAC1_CH1, Circular, Half Word / Half Word
- TIM7: activated, Prescaler 0, Period 2499, Trigger Event Selection **Update Event**
- FreeRTOS: CMSIS_V1. SYS → Timebase Source: **TIM6**
- NVIC: EXTI line[15:10] and DMA1 channel1 at priority 5

## Tuning

| Constant | File | Value |
|---|---|---|
| `MORSE_DIT_MS_DEFAULT` | `morse_encoder.h` | 120 ms (~10 WPM): dot < 240 ms ≤ dash |
| `MORSE_CHAR_GAP_DITS` / `MORSE_WORD_GAP_DITS` | `morse_encoder.h` | 3 / 7 dits |
| `MORSE_ADAPTIVE_DIT` | `encoder_tasks.h` | 0 (off) |
| `MORSE_DEBOUNCE_MS` | `encoder_tasks.h` | 15 ms |
| `MORSE_AUDIO_TABLE_LEN` | `morse_audio.h` | 48 → 48000 / 48 = 1000 Hz |
| `MORSE_AUDIO_AMPLITUDE` | `morse_audio.h` | 2047 (full volume) |
