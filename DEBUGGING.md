# morse32 — Debugging Log and Analysis

This document records the symptoms, the log evidence gathered on the target,
the root-cause analysis so far, and the hardware isolation tests that remain.

Log excerpts below are **condensed/representative**, not complete captures.
The exact numeric values called out (140 072 µs, 180 026 µs, ~135 6xx µs,
73 351 µs) were observed on the target.

---

## 1. Symptom timeline

1. **No RX output at all.**
   TX prints worked, but the decoder never printed `[RX] Decoded: ...`.

2. **After restoring RX printing:** genuine symbols were decoded, but the log
   was flooded with `dup` events and false `DOT` decodes while TX was
   connected.

3. **With TX disconnected:** no false bursts; only no-signal timeouts.

4. **Pending:** determine why TX emits extra bursts while connected.

---

## 2. Issue 1 — no RX output

### Root cause

`Core/Src/main.c` had the RX decode block commented out and never called
`rx_debug_flush()`.

### Fix

Restored:

- `rx_listening_task()` in the main loop,
- `rx_debug_flush()` in the main loop,
- the `rx_get_symbol()` → `[RX] Decoded: ...` print block.

See `Core/Src/main.c:112-138`.

### Verification

- Firmware builds with `make -j8`.
- Host simulation decoded 8/8 symbols (38 ms modeled timeout, ±300 µs jitter).

---

## 3. Issue 2 — false symbols with TX connected

### 3.1 What the log showed

With TX connected, the RX log contained two kinds of activity.

**Genuine pairs (proof the link and decoder work):**

```
[TX] Transmitting symbol: NEXT_CHAR (2)
[RX DBG] first  echo=xxxx us gap=0 us
[RX DBG] PAIR   echo=xxxx us gap=140072 us
[RX] Decoded: NEXT_CHAR

[TX] Transmitting symbol: SPACE (3)
[RX DBG] first  echo=xxxx us gap=0 us
[RX DBG] PAIR   echo=xxxx us gap=180026 us
[RX] Decoded: SPACE
```

The gaps match the transmitted widths almost exactly (140 ms and 180 ms).

**A dense train of short detections:**

```
[RX DBG] first echo=3xxx us gap=0 us
[RX DBG] dup   echo=3xxx us gap=9xxx us
[RX DBG] dup   echo=4xxx us gap=18xxx us
[RX DBG] dup   echo=3xxx us gap=27xxx us
[RX DBG] dup   echo=5xxx us gap=36xxx us
[RX DBG] dup   echo=4xxx us gap=45xxx us
[RX DBG] dup   echo=6xxx us gap=54xxx us
[RX DBG] PAIR  echo=xxxx us gap=63xxx us   <-- classified DOT
[RX] Decoded: DOT (.)
```

- Echo widths were ~3 000–6 000 µs.
- The falls were roughly **9 ms apart**, continuously.
- The firmware's own TX log still showed only one symbol every 1500 ms.
- Therefore these were **extra bursts**, not firmware-commanded transmissions.

### 3.2 Why the false DOTs appear

`process_echo()` keeps the previous arrival anchor when `gap < 57 ms`:

```c
if (gap < GAP_MIN_US) {   /* 57 ms */
    dbg("dup", width, gap);
    return;               /* s_prev_fall_us is NOT updated */
}
```

A ~9 ms train therefore produces apparent gaps measured from the original
anchor:

```
fall:   0     9    18    27    36    45    54    63 ms
gap:         9    18    27    36    45    54    63 ms
action:    dup  dup   dup   dup   dup   dup   PAIR -> DOT
```

At 63 ms the gap falls inside the DOT window (57–63 ms), so a false DOT is
pushed to the FIFO and the anchor is cleared. The train then starts over.
If a detection is missed, a larger accumulated gap can occasionally resemble
a DASH, but the dominant false symbol is DOT.

### 3.3 Timing interpretation

For this RX module, Echo **falls when a burst is detected** (or at the
no-signal timeout). Thus the Echo width is the delay from the RX trigger to
the detected burst:

```
RX re-arm pulse (PC0)
        |
        +--> TX burst fires (suspected coupling)
        |         \
        |          ~3-6 ms acoustic/electrical path
        v                  v
RX Echo: __|‾‾‾‾‾‾‾‾‾‾‾‾‾‾|______
           rise          fall = burst detected
        |<-- 3-6 ms --->|
        |<----- ~9 ms loop period ----->|  (fall + 1 ms quiet + re-arm)
```

The ~9 ms period is the sum of:

- 3–6 ms detection latency (TX burst arriving after the RX trigger),
- 1 ms `RX_REARM_DELAY_US`,
- trigger/rise/firmware overhead.

The fact that the period is locked to the RX re-arm cycle is the key clue:
something in the RX re-arm path is causing TX to fire.

### 3.4 TX-only test

With the TX side silent/unplugged, the RX log showed:

```
[RX DBG] timeout echo=1356xx us gap=0 us
[RX DBG] timeout echo=1356xx us gap=0 us
...
[RX DBG] first   echo=73351 us gap=0 us
```

- Only the module's ~135.6 ms no-signal timeout (rate-limited to 1/s).
- No 3–6 ms detections and no dup chain.
- One isolated 73 351 µs detection; it was logged as `first` and never paired,
  so it was harmless. Likely an environmental ultrasonic transient or a
  one-off module artifact.
- This proves the RX module, TIM2 capture, calibration, timeout filtering,
  and debug path are working. The false detections require the TX side to be
  connected.

> Note: record whether the "TX disconnected" test removed **power/ground**
> from the TX module or only its Trig wire. The interpretation differs:
> - no bursts with TX unpowered → the TX module was emitting them;
> - no bursts with only Trig unplugged → the module is not self-triggering,
>   so the bursts were being driven through the Trig path.

---

## 4. Hypotheses

Ranked by fit to the evidence:

### H1 — RX trigger (PC0) is coupled to the TX trigger (PD14 / TX Trig)

Possible causes: shared breadboard row, stray jumper, solder bridge, or a
leftover wire from the old PB0 RX-trigger pin.

Predicted behavior:

- Every RX re-arm pulse also triggers the TX module.
- ~3–6 ms later the RX detects the burst.
- After 1 ms quiet the RX re-arms, repeating at ~9 ms.
- With TX disconnected, the loop disappears.
- **Check:** does the boot calibration line with TX connected show a short
  measurement/failure (fallback 30 000 µs)? If yes, the coupling is active
  even during boot. If calibration still reports ~135.6 ms, the coupling may
  be intermittent, power-dependent, or only present once the TX module is
  active.

### H2 — TX Trig input is floating/noisy and self-triggers

If the PD14→TX Trig connection is intermittent (breadboard contact) or the
Trig input has no pull-down, the TX module may fire on noise. The RX re-arm
pulse could capacitively couple into the high-impedance Trig input and start
the same ~9 ms loop.

Predicted behavior:

- Disconnecting PD14 from TX Trig while leaving TX powered may **not** stop
  the bursts (floating input).
- Adding a 10 kΩ pull-down at the TX module Trig may stop them.

### H3 — Supply/ground disturbance triggers TX

The RX module's trigger/rearm current pulses could disturb the 5 V or ground
rail enough to false-trigger the TX module.

Predicted behavior:

- Bursts correlate with RX activity but not with a specific PC0↔TX Trig
  continuity.
- Scope shows rail glitches synchronous with PC0.
- Separate supplies / extra decoupling changes the behavior.

### H4 — TX module self-oscillates only after being triggered once

Unlikely for a standard HC-SR04, but a damaged/modified module or long
unshielded wiring could behave this way.

Predicted behavior:

- Bursts continue with the TX Trig disconnected from the MCU and the module
  powered.
- Power-cycling the TX module stops them until the next real trigger.

### Rejected / not supported

- **RX decoder bug alone:** rejected. With TX disconnected there are no false
  detections, and genuine TX pairs decode correctly.
- **RX self-echo:** rejected. The RX transmitter transducer is removed, and the
  false train stops when TX is disconnected.
- **Morse symbol widths are wrong:** rejected. Observed genuine gaps
  140 072 µs and 180 026 µs are within ~72 µs/26 µs of nominal.

---

## 5. Hardware isolation checklist

Do these before changing decoder logic. Power off for continuity checks.

### 5.1 Continuity (DMM beep mode)

| Probe A | Probe B | Expected |
|---|---|---|
| TX module Trig pin | MCU PD14 (header D2) | **beep** (connected) |
| TX module Trig pin | MCU PC0 (header A5) | **no beep** |
| MCU PD14 | MCU PC0 | **no beep** |
| TX module Trig pin | PB0 / any other MCU pin | no beep |
| RX module Trig pin | MCU PC0 | beep |
| RX module Trig pin | PD14 / TX Trig | no beep |

Also:

- Inspect the breadboard rows under PD14, PC0, and the TX/RX Trig wires for
  shared rows or accidental bridges.
- Look for a leftover wire still connected to PB0 (the old RX trigger pin).
- Check that the TX and RX modules share ground with the MCU.
- Check the 5 V supply and decoupling.

### 5.2 Powered tests

1. **Unplug RX Trig from PC0, keep TX connected.**
   - Burst train stops → PC0 is reaching the TX trigger (H1/H2 confirmed).
   - Burst train continues → TX is self-triggering (H2/H4) or supply-driven
     (H3).

2. **Disconnect PD14 from TX Trig, keep TX powered.**
   - Bursts stop → they were driven through the Trig wire (H1).
   - Bursts continue → floating/self-triggering TX input (H2/H4).

3. **Scope/logic-analyzer (if available):**
   - Probe PC0 and TX Trig simultaneously.
   - Probe TX module Echo (if accessible) and the 5 V rail.
   - Look for a TX Trig pulse on every PC0 re-arm pulse, and/or rail glitches.

4. **Idle voltage on TX Trig:** should sit near 0 V except for rare 12 µs
   pulses (hard to see on a DMM; use a scope). A floating node may sit at an
   indeterminate voltage.

5. **Boot calibration with TX connected:** capture the first UART lines. A
   line like

   ```
   [RX] no-echo calibration failed, width threshold 30000 us
   ```

   means the RX's own trigger is already firing TX during calibration
   (strong evidence for H1/H2). A normal

   ```
   [RX] no-echo timeout 1356xx us, width threshold 135xxx us
   ```

   means TX was silent during calibration.

---

## 6. What a healthy log should look like

With the wiring fixed and the current firmware:

```
morse32 pulse test started
[RX] no-echo timeout 1356xx us, width threshold 135xxx us

[TX] Transmitting symbol: DOT (0)
[RX DBG] first echo=<short> us gap=0 us
[RX DBG] PAIR  echo=<short> us gap=60xxx us
[RX] Decoded: DOT (.)

[RX DBG] timeout echo=1356xx us gap=0 us      (rate-limited, expected)
...
[TX] Transmitting symbol: DASH (1)
[RX DBG] first echo=<short> us gap=0 us
[RX DBG] PAIR  echo=<short> us gap=100xxx us
[RX] Decoded: DASH (-)
```

Key points:

- Exactly one `first` and one `PAIR` per transmitted symbol.
- `PAIR` gaps near 60/100/140/180 ms, within ±3 ms.
- No `dup` chain; no `PAIR` gaps near 57–63 ms caused by a 9 ms train.
- Timeouts between symbols are normal: the RX keeps triggering/listening while
  TX waits 1500 ms.
- The decoded symbol matches the preceding `[TX]` line.

---

## 7. Open questions

1. Was the "TX disconnected" test a power removal or only a Trig-wire removal?
2. What did the boot calibration print with TX connected?
3. Does the TX module have a pull-down on its Trig input?
4. Are the modules on the same 5 V rail, and how is the 3.3 V trigger level
   handled?
5. Does the ~9 ms train stop when RX Trig is unplugged from PC0?
6. Does a scope show PC0 and TX Trig pulses coincident?

Answering 1–3 and running the 5.2 tests will distinguish H1/H2/H3/H4. Only
then implement the software hardening in `NEXT_STEPS.md`.
