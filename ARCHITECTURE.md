# morse32 — Architecture

This document describes the implemented TX/RX design, the signal model, the RX state machine, decoding rules, and known limitations. File/line references are against the working tree at the 2026-11-25 snapshot.

---

## 1. System overview

```
                 STM32L4S5 (120 MHz)
                ┌────────────────────┐
   TIM2 CH1 ────┤ PA15  (Echo in)    │
   GPIO out ────┤ PC0   (RX Trig)    │
   GPIO out ────┤ PD14  (TX Trig)    │
   USART1   ────┤ PB6/PB7            │
                └────────────────────┘
                   │            │
                   │            └── RX HC-SR04 (transmitter removed)
                   │                  Echo = detection/timeout signal
                   └─────────────── TX HC-SR04 (receiver removed)
                                      Trigger = 12 µs pulse -> burst
```

- The **TX module** turns a 12 µs Trig pulse into an ultrasonic burst.
- The **RX module** is triggered by a 12 µs pulse. Its Echo output rises at the
  trigger and falls when it either detects a burst or reaches its internal
  no-signal timeout.
  - Therefore the **falling edge is the burst-arrival timestamp** used by the
    decoder.
  - Echo width (rise→fall) is the **trigger-to-detection delay**, not the
    duration of the burst. A short width means "burst heard"; a long width
    means "module timeout, nothing heard".
- Morse symbols are encoded in the **start-to-start interval between two TX
  bursts**. RX reconstructs that interval from consecutive Echo falls.

Observed on the target RX module: detection latency 3 000–6 000 µs, no-signal
timeout ~135 600 µs.

---

## 2. TX path

Files: `Core/Src/Transmission/tx.c`, `Core/Inc/Transmission/tx.h`,
`Core/Src/Transmission/common.c`.

### Functions

- `tx_init()` drives `TX_TRIG` low.
- `trig_pulse(port, pin)` (in `common.c`) drives the pin high for
  `TRIG_PULSE_US` (12 µs) using a DWT-based busy wait, then low.
- `tx_send_pulse_pair(width)`:
  1. `t0 = now_us()`
  2. first `trig_pulse()` → burst 1
  3. wait until `t0 + width * 1000` (1 MHz timer units); while waiting call
     `rx_listening_task()` so the RX side keeps running
  4. second `trig_pulse()` → burst 2

  The pair is **start-to-start**: burst 2 starts exactly `width` ms after
  burst 1, regardless of how long burst 1 itself lasts.
- `tx_send_symbol(symbol)` maps DOT/DASH/NEXT_CHAR/SPACE to
  `DOT_WIDTH`/`DASH_WIDTH`/`NEXT_CHAR_WIDTH`/`SPACE_WIDTH`.

### Main-loop test sequence

`Core/Src/main.c:140-156`: every 1500 ms, transmit the next symbol from
`{ DOT, DASH, NEXT_CHAR, SPACE }` and print
`[TX] Transmitting symbol: ...`.

### TX timestamp caveat

`g_last_tx_trig_us` (`common.c:5`, declared in `common.h:38`) is currently
written only by `tx_send_pulse()` (`tx.c:13`). `tx_send_pulse_pair()` calls
`trig_pulse()` directly and does **not** update it. The planned RX gate needs
this updated for both bursts.

---

## 3. RX path

Files: `Core/Src/Transmission/rx.c`, `Core/Inc/Transmission/rx.h`.

### Hardware setup

- TIM2 is a 32-bit free-running 1 MHz counter (`PSC=119` at 120 MHz; wrap
  ~71 min).
- CH1 on PA15, alternate function AF1, **both edges**, pull-down, no filter.
- TIM2 IRQ enabled at priority 0 (`stm32l4xx_hal_msp.c`).

### ISR — `HAL_TIM_IC_CaptureCallback` (`rx.c:97`)

The ISR does no decoding and no printing:

1. Read the capture register into `s_t_edge_us`.
2. Read the Echo pin to distinguish rising vs falling.
3. On a rising edge in `RX_WAIT_RISE`: record `s_t_rise_us`, go to
   `RX_WAIT_FALL`.
4. On a falling edge in `RX_WAIT_FALL`: record `s_t_fall_us`, go to `RX_DONE`.

### State machine

| State | Meaning | Exit |
|---|---|---|
| `RX_IDLE` | Ready to trigger a new window | `rx_listening_task()` triggers when Echo is low and ≥ `RX_REARM_DELAY_US` (1000 µs) has elapsed since the last edge |
| `RX_WAIT_RISE` | Triggered, waiting for Echo high | Rise → `RX_WAIT_FALL`; no rise within `RX_RISE_TIMEOUT_MS` (5 ms) → `RX_IDLE` |
| `RX_WAIT_FALL` | Listening window open (Echo high) | Fall → `RX_DONE`; no fall within `RX_STALL_TIMEOUT_MS` (400 ms) → `RX_IDLE` |
| `RX_DONE` | Window complete; main must process | `rx_listening_task()` copies timestamps, returns to `RX_IDLE`, calls `process_echo()` |

Because the module ignores triggers while its window is open, the firmware
re-triggers only after the Echo line has been low for 1 ms. The resulting
"deaf" interval is small relative to the 60–180 ms symbol periods.

### Calibration — `rx_init()`, `rx_calibrate()` (`rx.c:147-183`)

Called before `tx_init()`, with TX silent:

1. Run a trigger→Echo window twice; measure `fall - rise`.
2. Take the largest measured width (`max_width`).
3. If `max_width >= 5000 µs`, set
   `s_no_echo_us = max_width - 1500 µs`.
4. Otherwise fall back to `RX_NO_ECHO_THRESHOLD_US` (30 000 µs) and log a
   calibration failure.

The largest-of-two rule rejects a stray short detection during calibration.
Typical boot log on this hardware:

```
[RX] no-echo timeout 1356xx us, width threshold 135xxx us
```

This module does **not** use the usual 38 ms timeout, which is why the
auto-calibration was added.

### Decoder — `process_echo()` (`rx.c:209-252`)

Inputs: `rise`, `fall` timestamps of one completed Echo window.
`width = fall - rise`.

1. `width < RX_MIN_VALID_US` (150 µs) → `glitch`, discard.
2. `width >= s_no_echo_us` → module timeout (no burst), discard. Timeout
   debug messages are rate-limited to one per second.
3. Otherwise a burst was heard. Its **arrival time is `fall`**.
4. If there is a previous arrival anchor:
   - `gap = fall - prev_fall`
   - `gap < GAP_MIN_US` (57 ms): log `dup`, **ignore but keep the old
     anchor**.
   - `gap <= GAP_MAX_US` (183 ms): classify with ±3 ms tolerance; on a match
     push the symbol to the FIFO, clear the anchor, log `PAIR`.
   - Otherwise (gap > 183 ms or not in any bucket) log `resync` and make this
     arrival the new anchor.
5. If there was no anchor: log `first` and make this arrival the anchor.

### Symbol FIFO

8 entries (`SYM_FIFO_LEN`). `rx_get_symbol()` pops one; a full FIFO drops new
symbols.

### Debug ring

16 entries (`DBG_LEN`), tags: `first`, `PAIR`, `dup`, `resync`, `timeout`,
`glitch`. `rx_debug_flush()` (`rx.c:77`) prints and drains it from the main
loop. `RX_DEBUG=2` enables all tags; timeouts are rate-limited.

---

## 4. Why a genuine symbol produces two events

For a TX `DOT` (two bursts 60 ms apart):

```
RX Echo:  __|‾‾‾‾|________________________________________|‾‾‾‾|__________
             rise fall (burst 1 arrival)                 rise fall (burst 2)
                |<-- 60 ms between falls (arrival times) -->|
```

- First fall → `first` (no anchor yet).
- Second fall → `PAIR gap≈60000 µs` → classify DOT → FIFO.
- TX waits 1500 ms before the next symbol, so the RX sees many timeout
  windows in between (rate-limited logs).

The decoded symbol printed by `main.c` corresponds to the gap between the two
bursts, i.e. the symbol that was transmitted.

---

## 5. Timing summary

| Parameter | Value |
|---|---:|
| Trigger pulse | 12 µs |
| Symbol start-to-start widths | 60 / 100 / 140 / 180 ms |
| RX acceptance tolerance | ±3 ms |
| Minimum accepted gap | 57 000 µs |
| Maximum accepted gap | 183 000 µs |
| Minimum valid Echo width (burst heard) | 150 µs |
| Observed burst-detection latency | 3 000–6 000 µs |
| Observed no-signal Echo timeout | ~135 600 µs |
| RX re-arm quiet time | 1 000 µs |
| Rise timeout | 5 ms |
| Window stall timeout | 400 ms |
| TX self-test period | 1500 ms |

---

## 6. Host simulation

Session artifact: `/tmp/opencode/rxsim` (not in the repo).

- `sim.c` — models an HC-SR04 receive module with:
  - 38 ms no-echo timeout,
  - ±300 µs detection jitter,
  - 12 µs Trig pulses,
  - TX burst pairs at 60/100/140/180 ms.
- `rx.c`, `main.h`, `Transmission/rx.h`, `Transmission/common.h` — copied/stubbed
  versions of the firmware decoder.
- Stub HAL/timing layer provides `HAL_GetTick`, `now_us`, GPIO echo level,
  `trig_pulse`, and `HAL_TIM_IC_Start_IT`.
- `htim2.Instance = TIM2` and `htim2.Channel = HAL_TIM_ACTIVE_CHANNEL_1` must
  be set for the capture callback guard to pass.

Result at snapshot: **8/8 symbols decoded**.

---

## 7. Known limitations / risks

1. **No TX-evidence gate.**
   Any burst the RX hears is trusted, regardless of whether the firmware just
   fired a TX trigger. A noise burst or a self-triggered TX module can enter
   the pairing logic.

2. **Unbounded `dup` accumulation.**
   On `gap < 57 ms`, the previous anchor is kept. A periodic train of short
   gaps (e.g. every ~9 ms) therefore walks the apparent gap upward until it
   lands in the DOT window (57–63 ms), producing a false symbol. This is the
   mechanism behind the observed false DOTs. A bounded dup chain (or TX gate)
   is needed.

3. **Calibration assumes TX silence and a healthy RX module.**
   If the RX starts while TX is firing (e.g. PC0→TX coupling), calibration
   can measure short windows and fall back to 30 000 µs. Because the actual
   timeout is ~135.6 ms, that fallback would misclassify timeouts as bursts.
   Check the boot calibration line after any wiring change.

4. **Deaf interval after each fall.**
   The firmware waits 1 ms of quiet before re-triggering. A burst arriving in
   that interval is missed. Genuine pairs are ≥60 ms apart, so this is not a
   problem for the current encoding.

5. **1 MHz timer wrap.**
   `now_us()` wraps every ~71 min. Code uses unsigned/int32 subtraction, so
   comparisons are wrap-safe; keep it that way.

6. **Blocking UART logging.**
   `log_printf()` is a blocking HAL UART transmit (100 ms timeout) into a
   128-byte buffer. `rx_debug_flush()` must only run from the main loop, never
   inside the TX pair wait, or the second burst slips.

7. **Test sequence is not a full Morse message.**
   Each symbol is transmitted independently every 1500 ms; there is no
   character/gap encoding beyond the four period widths.
