# morse32 — Next Steps

The RX decoder and the acoustic path are proven. The remaining problem is
extra TX bursts between intended symbols. **Fix/diagnose the wiring first**;
then add software hardening so the decoder cannot turn a noise train into
symbols.

---

## Step 0 — Decide what "TX disconnected" meant

Before repeating tests, record whether the previous TX-off test:

- removed **power/ground** from the TX module, or
- only unplugged its **Trig** wire.

The two results distinguish "the TX module emits bursts" from "the Trig input
is being driven/self-triggering". See `DEBUGGING.md` §4.

---

## Step 1 — Hardware isolation (do first)

Power off.

1. **Continuity checks**
   - TX Trig ↔ PD14 (D2): must beep.
   - TX Trig ↔ PC0 (A5): must **not** beep.
   - PD14 ↔ PC0: must **not** beep.
   - TX Trig ↔ PB0/any other pin: must not beep.
   - RX Trig ↔ PC0: must beep; RX Trig ↔ PD14/TX Trig: must not beep.
2. Inspect breadboard rows under PD14/PC0/TX Trig for shared rows or bridges.
3. Look for a leftover wire on **PB0** (the old RX trigger pin).
4. Verify common ground between MCU and both modules; check the 5 V rail.
5. Add a 10 kΩ pull-down at the TX module Trig if the line can float.

Then power on, TX connected:

6. Unplug RX Trig from PC0.
   - ~9 ms burst train stops → PC0 is reaching the TX trigger.
   - Train continues → TX self-triggering / supply issue.
7. Reconnect RX Trig; unplug PD14 from TX Trig (leave TX powered).
   - Bursts stop → driven through the Trig wire.
   - Bursts continue → floating/self-triggering TX input.
8. Capture the boot calibration line with TX connected.
   - `no-echo calibration failed, width threshold 30000 us` → the RX's own
     trigger is firing TX during boot (strong coupling evidence).
   - `no-echo timeout 1356xx us, width threshold 135xxx us` → TX was silent
     during calibration.
9. Optional scope/logic analyzer: probe PC0 and TX Trig together; check for a
   TX Trig pulse on every PC0 re-arm, and check the 5 V rail for glitches.

**Do not leave PC0 and PD14 shorted together.** Both are push-pull outputs;
contention can damage the pins. Fix the wiring before further long tests.

### Decision

- **Coupling confirmed (H1/H2):** fix wiring/stray bridge; add a pull-down if
  needed. Then re-run the self-test and confirm the log is clean.
- **TX self-triggers even with Trig disconnected (H4):** replace/inspect the
  TX module; software gating will mask it but the module is faulty.
- **Supply/ground issue (H3):** improve decoupling/grounding; consider a
  separate 5 V supply with common ground.

Only after this should software changes be judged.

---

## Step 2 — Software fix: require TX evidence for each RX detection

Even with clean wiring, the current decoder trusts any burst. A TX-evidence
gate makes false bursts (self-triggering, environmental noise, coupling) unable
to enter the pairing logic.

### 2.1 Track every TX trigger

`Core/Inc/Transmission/common.h`:

```c
extern volatile uint32_t g_last_tx_trig_us;
extern volatile uint32_t g_tx_trig_count;   /* increments on every TX trig */
```

`Core/Src/Transmission/common.c`:

```c
volatile uint32_t g_tx_trig_count = 0;
```

`Core/Src/Transmission/tx.c` — update both bursts in
`tx_send_pulse_pair()`, not just `tx_send_pulse()`:

```c
void tx_send_pulse_pair(US_SYMBOL_PERIOD_WIDTH width) {
    uint32_t t0 = now_us();

    g_last_tx_trig_us = t0;
    g_tx_trig_count++;
    trig_pulse(TX_TRIG_GPIO_Port, TX_TRIG_Pin);

    wait_until_us(t0 + width * 1000U);

    g_last_tx_trig_us = now_us();
    g_tx_trig_count++;
    trig_pulse(TX_TRIG_GPIO_Port, TX_TRIG_Pin);
}
```

and in `tx_send_pulse()`:

```c
g_last_tx_trig_us = now_us();
g_tx_trig_count++;
trig_pulse(...);
```

Cortex-M4 32-bit reads/writes of aligned `volatile uint32_t` are atomic.

### 2.2 Gate valid detections in RX

Add a config macro near the other RX tunables:

```c
/* A burst is trusted only if a TX trigger happened at most this long before
 * its falling edge (observed detection latency is 3-6 ms). */
#ifndef RX_TX_MATCH_US
#define RX_TX_MATCH_US 20000U
#endif
```

Add main-context state:

```c
static uint32_t s_tx_count_seen;
```

In `process_echo()`, after the glitch/timeout checks and **before** pairing:

```c
if (g_tx_trig_count == s_tx_count_seen ||
    (uint32_t)(fall - g_last_tx_trig_us) > RX_TX_MATCH_US) {
    dbg("untx", width, 0);   /* no recent TX evidence: reject */
    return;
}
s_tx_count_seen = g_tx_trig_count;
```

Notes:

- Do this **after** `width >= s_no_echo_us` rejection; a module timeout must
  never be treated as a burst.
- Do **not** apply the gate in `measure_no_echo_window()`/`rx_calibrate()`;
  calibration deliberately listens without TX.
- The count check consumes an authorization, so one TX trigger cannot validate
  two detections. The timestamp check ensures the fall is close to the trigger.
- 20 ms covers the observed 3–6 ms latency with margin and is well below the
  60 ms minimum pair spacing. Measure and adjust if the actual latency differs.
- Add `untx` to the debug tag set; it is expected to fire for stray
  environmental echoes and, currently, for the false ~9 ms train.
- Wrap safety: both checks use unsigned subtraction / equality, so the ~71 min
  TIM2 wrap is harmless.

### 2.3 Optional second line of defense: bound the dup chain

The TX gate should eliminate the false train at the source of trust. To make
the decoder robust even if a future burst passes the gate, cap consecutive
`dup` events:

```c
#ifndef RX_MAX_DUP_STREAK
#define RX_MAX_DUP_STREAK 4U
#endif
static uint8_t s_dup_streak;

/* inside process_echo(), gap < GAP_MIN_US branch */
if (++s_dup_streak >= RX_MAX_DUP_STREAK) {
    /* Rebase the anchor so the apparent gap can never accumulate into a
     * symbol window. */
    s_prev_fall_us = fall;
    s_dup_streak = 0;
    dbg("dupcut", width, gap);
} else {
    dbg("dup", width, gap);
}
return;
```

Reset `s_dup_streak = 0` on `first`, `PAIR`, and `resync`.

Consider the trade-off: if a genuine burst produces several ring-down
detections, rebasing can delay/lose a pair. Test with the simulator and
real logs. The TX gate is the primary fix; this is defense in depth. A cap of
3–4 dups is a reasonable starting point.

---

## Step 3 — Extend the host simulation

Update `/tmp/opencode/rxsim/sim.c` (or copy the harness into the repo if it
should be kept):

1. **False-train injection:** after every RX re-arm, synthesize an Echo
   detection ~3–6 ms later (models PC0→TX coupling). Confirm:
   - current decoder: false DOTs appear;
   - gated decoder: all injected detections are rejected as `untx`, no false
     symbols.
2. **Genuine pairs:** keep the 60/100/140/180 ms TX model. Confirm 8/8 still
   decode with the gate enabled.
3. **Mixed traffic:** genuine pairs plus false-train/noise. Confirm one
   `first` + one `PAIR` per symbol and no extra symbols.
4. **Environmental stray:** inject a single 73 ms detection while TX is
   silent. Confirm it is rejected (no TX evidence).
5. **Wrap test (optional):** start `now_us` near `0xFFFFFFFF` to check
   subtraction.

---

## Step 4 — Build, flash, verify

```sh
make -j8
make flash
```

Capture UART at 115200 8N1. Acceptance criteria over at least a few minutes:

- Boot calibration reports ~135 6xx µs (not the 30 000 µs fallback).
- One `[TX]` line per 1500 ms.
- Exactly one `first` and one `PAIR` per transmitted symbol.
- `PAIR` gaps are 60/100/140/180 ms ±3 ms.
- `[RX] Decoded:` matches the preceding `[TX]` symbol (DOT → DOT, etc.).
- No unbounded `dup` chain and no false symbols between TX events.
- `timeout` lines at most once per second (rate-limited) are expected between
  symbols.
- Optional scope: PD14 pulses remain 12 µs wide and 60/100/140/180 ms apart.

If the wiring is fixed, the gate should be transparent for genuine symbols.
If the gate rejects genuine detections, the `RX_TX_MATCH_US` window or the
timestamp update points are wrong — inspect with `untx` debug events.

---

## Step 5 — Commit

Only when explicitly requested. Before committing:

- `git diff` to ensure no debug-only edits or CRLF churn are included,
- decide whether to commit the RX robustness work and TX gate together or
  separately,
- keep `main.h` line-ending changes separate from semantic changes.
