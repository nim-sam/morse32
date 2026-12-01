# morse32 — File Index

Snapshot: 2026-11-25, branch `transmission-retry`, HEAD `c762e20`.
Line numbers refer to the working tree at that time.

---

## Application (hand-written / edited)

### `Core/Src/main.c`

Main entry point and self-test loop.

| Lines | Contents |
|---|---|
| 24-26 | Includes `Transmission/common.h`, `tx.h`, `rx.h` |
| 45-47 | `htim2`, `huart1` handles |
| 71-159 | `main()` |
| 95-97 | CubeMX init: GPIO, TIM2, USART1 |
| 99-101 | `common_init()` → `rx_init()` → `tx_init()` |
| 102 | Boot banner |
| 113 | `rx_listening_task()` |
| 116 | `rx_debug_flush()` |
| 119-138 | `rx_get_symbol()` + `[RX] Decoded:` prints |
| 140-156 | 1500 ms TX test sequence: DOT, DASH, NEXT_CHAR, SPACE |
| 165-209 | `SystemClock_Config()` (MSI → PLL, 120 MHz) |
| 216-267 | `MX_TIM2_Init()`: PSC=119, 32-bit, CH1 both edges |
| 274-315 | `MX_USART1_UART_Init()`: 115200 8N1 |
| 322-358 | `MX_GPIO_Init()`: PC0/PD14 push-pull outputs, initially low |

### `Core/Inc/main.h`

- Lines 44-49: project pin defines inside `USER CODE BEGIN EC`:
  - `TX_TRIG_Pin` / `TX_TRIG_GPIO_Port` = PD14 / GPIOD
  - `RX_TRIG_Pin` / `RX_TRIG_GPIO_Port` = PC0 / GPIOC
  - `ECHO_RX_Pin` / `ECHO_RX_GPIO_Port` = PA15 / GPIOA
- The working tree removes a duplicate `ECHO_RX_Pin` define and converts line
  endings to CRLF (CubeMX-style).

### `Core/Inc/Transmission/common.h`

- 12-14: `TRIG_PULSE_US` = 12
- 20-23: symbol width constants 60/100/140/180 (ms)
- 28-31: `DOT`/`DASH`/`NEXT_CHAR`/`SPACE` enum values
- 34: `US_SYMBOL_TOLERANCE` = 3 ms
- 38: `g_last_tx_trig_us` declaration
- 41-55: API: `common_init`, `delay_us`, `now_us`, `trig_pulse`,
  `log_printf`

### `Core/Src/Transmission/common.c`

- 5: `g_last_tx_trig_us` definition
- 7-12: DWT cycle-counter init
- 14-18: `delay_us()`
- 20-22: `now_us()` reads TIM2 counter
- 24-28: `trig_pulse()` (12 µs high, then low)
- 30-42: `log_printf()` (blocking USART1, 128-byte buffer, 100 ms timeout)

### `Core/Inc/Transmission/tx.h`

- 8-10: `TX_PERIOD_MS` (unused legacy default)
- 12-24: TX API declarations
- 26-28: commented-out `tx_task()`

### `Core/Src/Transmission/tx.c`

- 5: `s_last_ms` (legacy, unused)
- 7-10: `tx_init()` drives TX Trig low
- 12-15: `tx_send_pulse()` (updates `g_last_tx_trig_us`)
- 19-24: `wait_until_us()`; services `rx_listening_task()` while waiting
- 26-31: `tx_send_pulse_pair()` (start-to-start pair, **does not** update
  `g_last_tx_trig_us` yet)
- 33-41: `tx_send_symbol()`

### `Core/Inc/Transmission/rx.h`

- 8-18: config macros `RX_NO_ECHO_THRESHOLD_US` (fallback 30 000),
  `RX_STALL_TIMEOUT_MS` (400)
- 20-34: API: `rx_init`, `rx_listening_task`, `rx_get_symbol`,
  `rx_debug_flush`

### `Core/Src/Transmission/rx.c`

| Lines | Contents |
|---|---|
| 7-35 | Tunables: min valid width 150 µs, re-arm 1000 µs, rise timeout 5 ms, `RX_DEBUG` 2, calibration margin 1500 µs, `GAP_MIN/MAX` |
| 37-42 | `rx_hw_state_t`: `RX_IDLE`, `RX_WAIT_RISE`, `RX_WAIT_FALL`, `RX_DONE` |
| 44-48 | ISR/main shared edge state |
| 50-54 | Main-context anchors, `s_no_echo_us` |
| 56-58 | 8-entry symbol FIFO |
| 60-89 | Debug ring (16 entries), `dbg()`, `rx_debug_flush()` |
| 91-94 | `echo_high()` |
| 97-115 | `HAL_TIM_IC_CaptureCallback()` — timestamp edges only |
| 119-142 | `measure_no_echo_window()` — blocking calibration window |
| 144-165 | `rx_calibrate()` — max of two, threshold = max − 1500 µs |
| 167-183 | `rx_init()` — starts TIM2 IC, calibrates, arms |
| 185-191 | `push_symbol()` |
| 193-206 | `near()` and `classify_gap()` |
| 209-252 | `process_echo()` — glitch/timeout filtering, pairing, dup/resync |
| 254-279 | `rx_listening_task()` — process done, timeouts, re-arm |
| 281-287 | `rx_get_symbol()` |

### `Core/Src/stm32l4xx_hal_msp.c`

- 88-112: TIM2 MSP: clock enable, PA15 AF1 TIM2, pull-down, NVIC priority 0
- 126-143: TIM2 MSP de-init

### `Core/Src/stm32l4xx_it.c`

- 204-213: `TIM2_IRQHandler()` → `HAL_TIM_IRQHandler(&htim2)`

### `startup_stm32l4s5xx.s`

Vector table and reset handler (CubeMX/vendor-generated, not application
logic).

### `STM32L4S5xx_FLASH.ld`

Linker script (CubeMX-generated).

---

## CubeMX / configuration

### `morse32.ioc`

Project configuration. Relevant entries:

- 13: TIM2 enabled
- 18-22: pins PC0, PD14, PA15 (JTDI), PB6, PB7
- 41: TIM2 IRQ enabled
- 44-46: PA15 = `S_TIM2_CH1`, pull-down
- 53-57: PC0 = GPIO output, no pull
- 58-59: PD14 = GPIO output
- 154-159: TIM2 CH1 input capture, **both edges**, prescaler 119
- 165: internal clock source

Regenerating with CubeMX can overwrite code outside `USER CODE` blocks; review
the diff carefully.

### `Makefile`

- 162: default `all` target builds ELF/HEX/BIN in `build/`
- 169-170: `flash` target uses `STM32_Programmer_CLI -c port=SWD ... -rst`
- 208: `clean`
- Compiler: `arm-none-eabi-gcc`, `-Wall`, `-Og`

---

## Generated / external (not part of the app logic)

- `Drivers/STM32L4xx_HAL_Driver/**` — ST HAL
- `Drivers/CMSIS/**` — CMSIS core/device headers
- `build/**` — objects, ELF, HEX, BIN, map
- `.mxproject` — CubeMX metadata

Do not edit vendor/generated files unless there is a concrete need.

---

## Session artifacts (outside the repo)

- `/tmp/opencode/rxsim/sim.c` — host simulation model of the RX module
- `/tmp/opencode/rxsim/sim_trace.c` — trace variant
- `/tmp/opencode/rxsim/rx.c`, `main.h`, `Transmission/**` — copies/stubs used
  to compile the firmware decoder on the host
- `/tmp/opencode/rxsim/sim`, `sim_trace` — built binaries
- Result: 8/8 symbols decoded with a 38 ms modeled timeout and ±300 µs
  jitter.

These are temporary; if they should be preserved, copy them into the repo and
add a build/test target.

---

## Session documentation (this repository root)

| File | Purpose |
|---|---|
| `CONTEXT.md` | Master context: hardware, encoding, status, findings, working tree |
| `ARCHITECTURE.md` | TX/RX design, state machine, decoder, timing, limitations |
| `DEBUGGING.md` | Log evidence, false-DOT arithmetic, hypotheses, isolation tests |
| `NEXT_STEPS.md` | Hardware checklist, TX gate design, dup bound, simulation, verification |
| `FILES.md` | This file index |
| `SOURCE_SNAPSHOT.md` | Concatenated source snapshot for quick offline context |

---

## Quick reference — key constants and symbols

| Symbol | Value / meaning |
|---|---|
| `TRIG_PULSE_US` | 12 µs |
| `DOT_WIDTH` | 60 ms |
| `DASH_WIDTH` | 100 ms |
| `NEXT_CHAR_WIDTH` | 140 ms |
| `SPACE_WIDTH` | 180 ms |
| `US_SYMBOL_TOLERANCE` | 3 ms |
| `GAP_MIN_US` | 57 000 µs |
| `GAP_MAX_US` | 183 000 µs |
| `RX_MIN_VALID_US` | 150 µs |
| `RX_REARM_DELAY_US` | 1 000 µs |
| `RX_RISE_TIMEOUT_MS` | 5 ms |
| `RX_STALL_TIMEOUT_MS` | 400 ms |
| `RX_CALIB_MIN_TIMEOUT_US` | 5 000 µs |
| `RX_TIMEOUT_MARGIN_US` | 1 500 µs |
| `RX_DEBUG` | 2 |
| `s_no_echo_us` | measured timeout − 1500 µs (target: ~134 1xx µs) |
| `SYM_FIFO_LEN` | 8 |
| `DBG_LEN` | 16 |
| `TX` self-test period | 1 500 ms |
