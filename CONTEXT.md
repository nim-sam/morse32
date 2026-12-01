# morse32 — Session Context

**Repository:** `/home/nsamaali/dev/morse32`
**Branch:** `transmission-retry`
**HEAD at snapshot:** `c762e20 Update PIN doc`
**Snapshot date:** 2026-11-25
**Status:** Firmware builds. RX decoder verified in simulation and on-target. Remaining issue is extra ultrasonic bursts emitted between intended TX symbols, which the RX then decodes as false symbols.

---

## 1. What the project does

One STM32L4S5 MCU drives two HC-SR04-style ultrasonic modules:

- **TX module** — receiver transducer removed, transmit-only.
- **RX module** — transmitter transducer removed, receive-only.
- The modules face each other.

Morse symbols are encoded as the **start-to-start period between two ultrasonic bursts** (each burst is produced by one 12 µs Trig pulse). The RX side measures the **falling edges of its Echo output** (burst arrival) and classifies the interval between consecutive bursts.

The MCU currently also runs a self-test: every 1500 ms it sends `DOT`, `DASH`, `NEXT_CHAR`, `SPACE` in rotation and prints both TX and RX events over UART.

---

## 2. Hardware / pin map

| Signal | MCU pin | Header label | Configuration |
|---|---|---|---|
| `TX_TRIG` | **PD14** | D2 | GPIO push-pull output |
| `RX_TRIG` | **PC0** | A5 | GPIO push-pull output |
| `ECHO_RX` | **PA15** | D9 | TIM2_CH1, AF1, input, pull-down |
| UART TX | **PB6** | ST-LINK VCP | USART1, 115200 8N1 |
| UART RX | **PB7** | ST-LINK VCP | USART1, 115200 8N1 |

- PA15 is shared with JTDI, but the board is used via SWD, so TIM2 input capture works.
- `PC0` is driven by the MCU **only** as the RX module trigger.
- `PD14` is driven by the MCU **only** as the TX module trigger.
- 5 V module supply and common ground are external; check wiring/supply during isolation.

Defines live in `Core/Inc/main.h` (`TX_TRIG_Pin`, `RX_TRIG_Pin`, `ECHO_RX_Pin`, and their ports).

---

## 3. Encoding and constants

| Symbol | Start-to-start width | Accepted RX gap (±3 ms) |
|---|---:|---:|
| `DOT` | 165 ms | 162 000–168 000 µs |
| `DASH` | 175 ms | 172 000–178 000 µs |
| `NEXT_CHAR` | 185 ms | 182 000–188 000 µs |
| `SPACE` | 195 ms | 192 000–198 000 µs |

Symbols are **chained**: each TX pulse ends one symbol and starts the next, so a symbol is the period between consecutive pulses (~6 symbols/s back to back). A gap longer than `TX_CHAIN_BREAK_MS` (228 ms) restarts the chain. Two hardware limits set the 165 ms floor: the receiver-less TX module stays busy ~135.6 ms after each Trig, and the RX module is blind ~139–153 ms after a detection (window timeout + ~3.5 ms Trig→rise + ~9 ms blanking, measured on hardware). Build-time asserts in `common.h`, `tx.h` and `rx.c` enforce these timing rules.

Other constants:

- `TRIG_PULSE_US` = 12 µs.
- TIM2: 1 MHz free-running counter (`PSC = 119` at 120 MHz), 32-bit, wraps every ~71 min.
- RX accepts burst detections only when Echo width is **< measured no-echo timeout** and **≥ 150 µs**.
- `GAP_MIN_US` = 57 000 µs (shorter gaps are treated as duplicates/ring-down).
- `GAP_MAX_US` = 183 000 µs (longer gaps trigger resync).
- `RX_REARM_DELAY_US` = 1000 µs of quiet before re-triggering the RX module.
- `RX_DEBUG` = 2 (bursts, pairs, glitches, rate-limited timeouts).

Measured on the target RX module:

- **No-echo timeout:** ~135 600 µs (not the usual 38 ms).
- **Received burst Echo width:** ~3 000–6 000 µs.
- Genuine decoded pair gaps observed: **140 072 µs** (`NEXT_CHAR`) and **180 026 µs** (`SPACE`).

---

## 4. Current implementation state

### TX (`Core/Src/Transmission/tx.c`, `Core/Inc/Transmission/tx.h`)

- `tx_init()` drives TX Trig low.
- `tx_send_pulse_pair(width)`:
  1. Reads `t0 = now_us()`.
  2. Fires the first 12 µs trigger.
  3. Busy-waits until `t0 + width*1000` while calling `rx_listening_task()`.
  4. Fires the second 12 µs trigger.
- `tx_send_symbol()` maps symbols to widths.
- `g_last_tx_trig_us` exists in `common.h`/`common.c` and is currently written **only** by `tx_send_pulse()`, **not** by `tx_send_pulse_pair()`. This matters for the planned TX-evidence gate.

### RX (`Core/Src/Transmission/rx.c`, `Core/Inc/Transmission/rx.h`)

- TIM2 CH1 captures **both edges** of Echo; the ISR only timestamps edges and advances a small state machine.
- Main context (`rx_listening_task`) processes completed Echo windows and re-arms the module.
- Calibration at `rx_init()` (TX must be silent):
  - Measures the no-signal Echo width twice.
  - Takes the maximum.
  - Sets `s_no_echo_us = max_width - 1500 µs`.
  - Falls back to 30 000 µs if measurement fails.
- `process_echo()`:
  - Rejects widths < 150 µs as glitches.
  - Rejects widths ≥ `s_no_echo_us` as module timeouts (no burst heard).
  - Otherwise treats the **falling edge as the burst arrival time**.
  - Pairs consecutive arrivals; gaps < 57 ms are logged as `dup` and ignored, but the previous anchor is retained.
  - Gaps in a symbol window (±3 ms) push a symbol to an 8-entry FIFO and clear the anchor.
  - Gaps > 183 ms or unmatched gaps cause `resync` (the current arrival becomes the new anchor).
- Debug events go into a 16-entry ring and are printed by `rx_debug_flush()` from the main loop.

### Main (`Core/Src/main.c`)

- Init order: `common_init()` → `rx_init()` → `tx_init()`.
- Main loop:
  - `rx_listening_task()`
  - `rx_debug_flush()`
  - `rx_get_symbol()` + `[RX] Decoded: ...` print
  - Every 1500 ms: print `[TX] Transmitting symbol: ...` and call `tx_send_symbol()`.

The RX print block and `rx_debug_flush()` call had been commented out earlier and were restored during this session.

---

## 5. Session history / findings

1. **Original symptom:** RX never produced decoded output.
   - Root cause: `main.c` had the RX print block commented out and never called `rx_debug_flush()`.
   - Fix: restored both in `Core/Src/main.c` (lines 112–138).

2. **RX robustness work:**
   - Added no-echo auto-calibration because this module's timeout is ~135.6 ms, not 38 ms.
   - Added debug ring with `first`, `PAIR`, `dup`, `resync`, `timeout`, `glitch` tags.
   - Reduced re-arm delay from 2000 µs to 1000 µs.
   - Enabled RX debug by default (`RX_DEBUG=2`).

3. **Verification:**
   - `make -j8` builds cleanly.
   - Host simulation in `/tmp/opencode/rxsim` decoded 8/8 symbols using a modeled HC-SR04 (38 ms timeout, ±300 µs detector jitter).

4. **On-target RX log analysis (TX connected):**
   - Genuine pairs were decoded: `gap=140072 µs` after `NEXT_CHAR`, `gap=180026 µs` after `SPACE`. This proves the acoustic TX→RX path and the decoder work.
   - At the same time, the RX heard short bursts (`echo≈3–6 ms`) roughly every **9 ms**, even though firmware transmits only one pair every 1500 ms.
   - The `dup` rule keeps the previous anchor on gaps < 57 ms, so the accumulated ~9 ms detections eventually produced a gap in the DOT window (57–63 ms) and false `DOT` decodes.
   - Conclusion: extra bursts are being emitted between intended symbols, and the unbounded `dup` chain converts them into symbols.

5. **TX-disconnected test:**
   - With the TX module disconnected, the log showed only `timeout echo≈135 6xx µs` events (plus one isolated `first echo=73351 µs`).
   - No false bursts, no dup chain.
   - Conclusion: the RX side is healthy; the extra bursts originate on the TX side (or from coupling into the TX trigger path).

6. **Leading hypothesis:**
   - The RX trigger line (`PC0` / header A5) is electrically coupled to the TX trigger (`PD14` / TX module Trig), e.g. shared breadboard row, stray wire, or leftover wiring on the old PB0 trigger pin.
   - This creates a loop: RX re-arm pulse → TX fires → RX hears burst ~3–6 ms later → 1 ms quiet → RX re-arm pulse → repeat at ~9 ms.
   - Alternative: the TX module's Trig input is floating/noise-driven and fires on its own, with PC0 coupling making it periodic.

7. **Pending:** hardware isolation checks (continuity, unplug tests) and, if desired, software hardening (TX-timestamp gate + bounded dup chain).

---

## 6. Working tree at snapshot

**Branch:** `transmission-retry`
**HEAD:** `c762e20 Update PIN doc`

Recent commits made during the session:

- `c762e20` — Update PIN doc
- `cf86cdf` — Moved pin definitions to main.h

Uncommitted changes (per `git status`):

| File | Change |
|---|---|
| `Core/Src/main.c` | Restored RX decode print and `rx_debug_flush()` |
| `Core/Src/Transmission/rx.c` | Calibration, debug ring, decoder/dup/resync logic, 1 ms re-arm |
| `Core/Inc/Transmission/rx.h` | API/config comments, removed unused `RX_RETRIGGER_GUARD_US` |
| `Core/Src/Transmission/tx.c` | Pair wait services RX via `rx_listening_task()`; includes `rx.h` |
| `Core/Inc/main.h` | Removes duplicate `ECHO_RX_Pin` define; rest is CRLF line-ending churn |

`make -j8` is up to date with these changes.

**Important:** these files are not committed. Do not lose the uncommitted work when switching branches or resetting.

---

## 7. Build / run

```sh
make -j8        # build ELF/HEX/BIN into build/
make flash      # flash via STM32_Programmer_CLI (SWD) and reset
```

Host decoder simulation (session artifact, not in repo):

```sh
cd /tmp/opencode/rxsim
./sim
```

It compiles `sim.c` + a copy of `rx.c` against stub HAL/timing code. It models:
- 38 ms module no-echo timeout,
- ±300 µs detector jitter,
- 12 µs TX pulses and burst pairs at 60/100/140/180 ms.

Result at snapshot: **8/8 symbols decoded**.

---

## 8. Immediate next action

Run the hardware isolation checks in `NEXT_STEPS.md` before changing more firmware:

1. Power off, continuity-check TX Trig ↔ PD14, TX Trig ↔ PC0, PD14 ↔ PC0 (expected: only the first beeps), and inspect for leftover wires on PB0.
2. Power on with TX connected but RX Trig disconnected from PC0. If the ~9 ms burst train stops, the PC0→TX trigger coupling is confirmed.
3. If bursts continue with RX Trig unplugged, the TX module/Trig input is self-triggering.

Only after the wiring result is known should the software gate/bounded-dup changes be implemented.

---

## 9. Related documents

| File | Contents |
|---|---|
| `ARCHITECTURE.md` | Detailed TX/RX design, state machine, timings, limitations |
| `DEBUGGING.md` | Log evidence, arithmetic of the false-DOT bug, isolation procedures |
| `NEXT_STEPS.md` | Hardware checklist and concrete software fix plan |
| `FILES.md` | File-by-file index with line references |
| `SOURCE_SNAPSHOT.md` | Concatenated snapshot of the hand-written project sources |
