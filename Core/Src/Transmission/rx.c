#include "Transmission/rx.h"
#include "Transmission/common.h"
#include "Transmission/tx.h"
#include "main.h"
#include <stdbool.h>
#include <stddef.h>

/* ===========================================================================
 * RX configuration macros
 *
 * Background for all of them: the RX module is an HC-SR04 with its
 * transmitter removed. After each Trig pulse it raises Echo and keeps it high
 * until it hears a 40 kHz burst (Echo falls = burst ARRIVAL time) or until
 * its internal no-signal timeout (~135.6 ms on this clone). So an Echo window
 * is "listening time", and its width is the delay from window start to
 * detection, not the length of the burst.
 *
 * Macros wrapped in #ifndef can be overridden from the build, e.g.
 * -DRX_DEBUG=1, without editing this file.
 * ======================================================================== */

/* --- Echo window handling ----------------------------------------------- */

/* RX_MIN_VALID_US (150 us)
 * Shortest Echo width treated as a real detection. Narrower pulses are
 * electrical spikes on PA15 (logged as "glitch" at RX_DEBUG 2). A real
 * window cannot close this fast because the module's own 8-cycle 40 kHz
 * burst alone takes ~200 us after Trig.
 * Too high: bursts that arrive right after a window opens get dropped.
 * Too low: spikes start being decoded as bursts. */
#ifndef RX_MIN_VALID_US
#define RX_MIN_VALID_US 150U
#endif

/* RX_REARM_DELAY_US (1000 us)
 * After any Echo edge, the line must stay low this long before the next RX
 * Trig is sent. Gives the module time to return to idle so it accepts the
 * trigger. This is the main part of the RX "deaf time": a burst arriving
 * between a window closing and the next one opening is missed.
 * Too high: more deaf time, more lost bursts.
 * Too low: the module ignores the trigger and RX_RISE_TIMEOUT_MS fires. */
#ifndef RX_REARM_DELAY_US
#define RX_REARM_DELAY_US 1000U
#endif

/* RX_RISE_TIMEOUT_MS (5 ms)
 * Echo normally rises ~0.3-0.5 ms after Trig. If it hasn't risen after this
 * long, the trigger was ignored, so the state machine goes back to idle and
 * re-triggers. Measured with the 1 ms HAL tick, so it really fires between
 * 5 and 6 ms. */
#ifndef RX_RISE_TIMEOUT_MS
#define RX_RISE_TIMEOUT_MS 5U
#endif

/* (RX_STALL_TIMEOUT_MS and RX_NO_ECHO_THRESHOLD_US live in rx.h: the
 * give-up time for an Echo that never falls, and the fallback width
 * threshold used if calibration fails.) */

/* --- Noise rejection ----------------------------------------------------- */

/* RX_MAX_DUP_STREAK (2)
 * A detection less than GAP_MIN_US after the anchor can't be a symbol end,
 * so it's a "dup" and is ignored. Real ring-down or reflections give one or
 * two of those after a burst. Once more than this many arrive in a row, it's
 * a noise train (the old ~9 ms train): the anchor is dropped ("noise") so the
 * growing gap can never add up to a valid symbol width (that was the old
 * false-DOT bug). */
#ifndef RX_MAX_DUP_STREAK
#define RX_MAX_DUP_STREAK 2U
#endif

/* RX_TX_GATE (1 = on)
 * Self-test only, where TX and RX run on the same MCU. A detection is only
 * accepted if tx.c fired a Trig shortly before it (see RX_TX_MATCH_US), and
 * each Trig can validate one detection at most (g_tx_trig_count). Everything
 * else is rejected as "untx". This is what keeps symbols decoding while the
 * hardware noise is present.
 * Set to 0 for a real two-board link: there the RX can't see TX triggers,
 * and every burst would be rejected. */
#ifndef RX_TX_GATE
#define RX_TX_GATE 1
#endif

/* RX_TX_MATCH_US (20 000 us)
 * Longest delay from a TX Trig to the RX falling edge that still counts as
 * caused by that Trig. Covers acoustic flight time (~3 ms per metre) plus
 * module latency (observed 1-6 ms), with margin. Must stay well below
 * DOT_WIDTH so one Trig can't vouch for the next symbol's burst. */
#ifndef RX_TX_MATCH_US
#define RX_TX_MATCH_US 20000U
#endif

/* --- Diagnostics --------------------------------------------------------- */

/* RX_DEBUG (0 = off)
 * 0: no debug output; the ring buffer and every dbg() call compile out.
 * 1: one event per decoder decision, printed by rx_debug_flush():
 *    first   burst stored as the anchor, waiting for the next one
 *    SYM     symbol decoded (gap = measured period)
 *    dup     burst too close to the anchor, ignored
 *    noise   too many dups in a row, anchor dropped
 *    resync  gap matched no symbol, this burst becomes the new anchor
 *    untx    no matching TX trigger (RX_TX_GATE), ignored
 *    expire  anchor waited longer than ANCHOR_EXPIRE_US, dropped
 * 2: level 1, plus "glitch", "timeout" (no burst, at most 1/s) and the boot
 *    calibration result line.
 * Each printed line costs ~5 ms of UART time in the main loop. In a noisy
 * stretch that can exceed the 165 ms TX budget and cause timing violations
 * that come from the logging, not the link. */
#ifndef RX_DEBUG
#define RX_DEBUG 0
#endif

/* --- Boot calibration of the no-signal timeout --------------------------- */

/* The module's no-signal Echo timeout varies between HC-SR04 clones
 * (commonly 30-38 ms, ~135.6 ms on this one). rx_calibrate() measures it at
 * boot, while TX is still silent, so "nothing heard" windows are never
 * mistaken for a received burst.
 *
 * RX_CALIB_SAMPLES (5)
 *   Number of windows measured, after waiting for Echo to be quiet. Windows
 *   shorter than RX_CALIB_MIN_TIMEOUT_US are discarded; the median of the
 *   rest is used if at least 3 are valid. Boot takes ~1 s.
 * RX_CALIB_MIN_TIMEOUT_US (5000 us)
 *   Sanity floor. A median below this means the windows were closed by
 *   noise, not by the timeout, so calibration failed: RX falls back to
 *   RX_NO_ECHO_THRESHOLD_US (rx.h) and prints the "FAILED" warning.
 * RX_TIMEOUT_MARGIN_US (1500 us)
 *   Width threshold = measured timeout - this margin. Anything at least
 *   this wide is treated as "no burst". The margin absorbs jitter in the
 *   module's own timeout. Cost: a burst arriving in the last 1.5 ms of a
 *   window is discarded. */
#define RX_CALIB_SAMPLES        5U
#define RX_CALIB_MIN_TIMEOUT_US 5000U
#define RX_TIMEOUT_MARGIN_US    1500U

/* --- Symbol decoding limits (derived from common.h, don't edit here) ---- */

/* GAP_MIN_US (162 000 us) = shortest symbol - tolerance (DOT, 165 - 3 ms).
 *   A gap shorter than this can't end any symbol, so it's a "dup".
 * GAP_MAX_US (198 000 us) = longest symbol + tolerance (SPACE, 195 + 3 ms).
 *   A longer gap can't be a symbol: the chain was broken (lost pulse, TX
 *   idle or a timing-violation restart), so the decoder resyncs. */
#define GAP_MIN_US ((DOT_WIDTH - US_SYMBOL_TOLERANCE) * 1000U)
#define GAP_MAX_US ((SPACE_WIDTH + US_SYMBOL_TOLERANCE) * 1000U)

/* RX blind zones (measured on hardware with RX_DEBUG=1)
 * After a detection, if nothing else arrives the RX module's windows chain:
 *   re-arm delay (RX_REARM_DELAY_US, 1 ms) + Trig->Echo rise (~3.5 ms)
 *   + no-signal window (~134.6-135.6 ms, calibrated at boot)
 *   + re-arm + rise again, so the next window opens ~143.7 ms after the
 *   detection. The module also can't register a burst in roughly the first
 *   9 ms of a window. So bursts arriving ~139-153 ms after the previous one
 *   are detected late (seen as 153.6 ms) or lost.
 * The constants below model that with some headroom. The asserts make the
 * build fail if any accepted period (+/- tolerance, +3 ms slack) can land in
 * the first blind zone or reach the second one (one window later).
 * If you change the RX module, re-measure: run with RX_DEBUG=1 and look at
 * a SYM event; window rise time after the previous burst = gap - echo. */
#define RX_NO_ECHO_MAX_MS     136U   /* longest calibrated no-signal window */
#define RX_TRIG_TO_RISE_MS    4U     /* measured ~3.5 ms                    */
#define RX_BLANKING_MS        9U     /* window start that can't hear bursts */
#define RX_REARM_CYCLE_MS     (1U + RX_TRIG_TO_RISE_MS)
#define RX_BLIND_START_MS     (RX_REARM_CYCLE_MS + RX_NO_ECHO_MAX_MS - 2U)
#define RX_BLIND_END_MS       (2U * RX_REARM_CYCLE_MS + RX_NO_ECHO_MAX_MS + RX_BLANKING_MS)
_Static_assert(DOT_WIDTH - US_SYMBOL_TOLERANCE > RX_BLIND_END_MS + 3U,
               "shortest symbol can land in the RX blind zone after a window timeout");
_Static_assert(SPACE_WIDTH + US_SYMBOL_TOLERANCE + 3U <
               RX_BLIND_START_MS + RX_REARM_CYCLE_MS + RX_NO_ECHO_MAX_MS - 2U,
               "longest symbol can reach the second RX blind zone");
/* The TX chain-break gap (tx.h) must never decode as a symbol. */
_Static_assert(TX_CHAIN_BREAK_MS * 1000U > GAP_MAX_US, "chain break could decode as a symbol");

/* ANCHOR_EXPIRE_US (218 000 us) = GAP_MAX_US + 20 ms
 * Once this long has passed since the anchor burst, no burst can complete a
 * symbol with it anymore, so the anchor is dropped ("expire"). The 20 ms
 * slack lets a burst captured while the main loop was busy still be paired
 * first. It must stay below TX_CHAIN_BREAK_MS (228 ms), so the anchor is
 * already cleared when TX restarts the chain. */
#define ANCHOR_EXPIRE_US (GAP_MAX_US + 20000U)
_Static_assert(ANCHOR_EXPIRE_US < TX_CHAIN_BREAK_MS * 1000U,
               "anchor would still be live when TX restarts the chain");

typedef enum {
    RX_IDLE = 0,    /* ready to trigger a new listening window  */
    RX_WAIT_RISE,   /* triggered, waiting for Echo to go high   */
    RX_WAIT_FALL,   /* Echo high, waiting for burst or timeout  */
    RX_DONE         /* Echo fell; main context must process it  */
} rx_hw_state_t;

/* ISR <-> main shared */
static volatile rx_hw_state_t s_state = RX_IDLE;
static volatile uint32_t s_t_rise_us;
static volatile uint32_t s_t_fall_us;
static volatile uint32_t s_t_edge_us;

/* main-context only */
static uint32_t s_arm_ms;
static uint32_t s_prev_fall_us;
static bool     s_have_prev = false;
static uint8_t  s_dup_streak;
static uint32_t s_no_echo_us = RX_NO_ECHO_THRESHOLD_US;
#if RX_TX_GATE
static uint32_t s_tx_count_seen;
#endif

/* SYM_FIFO_LEN (8): queue of decoded symbols waiting for rx_get_decoded().
 * Holds SYM_FIFO_LEN - 1 entries; when full, new symbols are dropped. At ~6
 * symbols/s the main loop drains it every symbol, so 7 is plenty. */
#define SYM_FIFO_LEN 8U
static rx_decoded_t s_fifo[SYM_FIFO_LEN];
static uint8_t   s_fifo_head, s_fifo_tail;

/* ---------------- debug ring (filled in task, printed from main) -------- */
#if RX_DEBUG
typedef struct { const char *tag; uint32_t width; uint32_t gap; } dbg_evt_t;
/* DBG_LEN (64): debug events buffered between rx_debug_flush() calls (63
 * usable). On overflow, events are counted and reported as "dropped N"
 * instead of vanishing silently. */
#define DBG_LEN 64U
static dbg_evt_t s_dbg[DBG_LEN];
static uint8_t   s_dbg_head, s_dbg_tail;
static uint32_t  s_dbg_dropped;

static void dbg(const char *tag, uint32_t width, uint32_t gap)
{
    uint8_t next = (uint8_t)((s_dbg_head + 1U) % DBG_LEN);
    if (next == s_dbg_tail) { s_dbg_dropped++; return; }
    s_dbg[s_dbg_head].tag = tag;
    s_dbg[s_dbg_head].width = width;
    s_dbg[s_dbg_head].gap = gap;
    s_dbg_head = next;
}

void rx_debug_flush(void)
{
    while (s_dbg_tail != s_dbg_head) {
        dbg_evt_t e = s_dbg[s_dbg_tail];
        s_dbg_tail = (uint8_t)((s_dbg_tail + 1U) % DBG_LEN);
        log_printf("[RX DBG] %-7s echo=%lu us gap=%lu us\r\n",
                   e.tag, (unsigned long)e.width, (unsigned long)e.gap);
    }
    if (s_dbg_dropped) {
        log_printf("[RX DBG] dropped %lu events (ring full)\r\n",
                   (unsigned long)s_dbg_dropped);
        s_dbg_dropped = 0;
    }
}
#else
#define dbg(t, w, g) ((void)0)   /* RX_DEBUG 0: debug calls compile to nothing */
void rx_debug_flush(void) {}
#endif

static inline bool echo_high(void)
{
    return HAL_GPIO_ReadPin(ECHO_RX_GPIO_Port, ECHO_RX_Pin) == GPIO_PIN_SET;
}

/* ISR: timestamps only. No decoding, no printing, no re-arming. */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || htim->Channel != HAL_TIM_ACTIVE_CHANNEL_1) {
        return;
    }

    uint32_t c = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);
    s_t_edge_us = c;

    bool high = echo_high();

    if (high && s_state == RX_WAIT_RISE) {
        s_t_rise_us = c;
        s_state = RX_WAIT_FALL;
    } else if (!high && s_state == RX_WAIT_FALL) {
        s_t_fall_us = c;
        s_state = RX_DONE;
    }
}

/* One blocking trigger -> Echo window, used only during calibration.
 * Returns the measured Echo width in us, or 0 if the module never answered. */
static uint32_t measure_no_echo_window(void)
{
    uint32_t start_ms = HAL_GetTick();

    s_state = RX_WAIT_RISE;
    s_arm_ms = start_ms;
    trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);

    while (s_state != RX_DONE) {
        if ((HAL_GetTick() - start_ms) > RX_STALL_TIMEOUT_MS) {
            s_state = RX_IDLE;
            return 0;
        }
    }

    uint32_t width = s_t_fall_us - s_t_rise_us;
    s_state = RX_IDLE;
    s_t_edge_us = s_t_fall_us;

    /* Keep the datasheet's ~60 ms cycle between triggers. */
    while ((HAL_GetTick() - start_ms) < 60U) { }

    return width;
}

/* With TX silent, every Echo window ends at the module's internal no-signal
 * timeout. Take the median of several windows (rejects a couple of stray
 * bursts) and treat anything shorter, minus a margin, as a burst heard. */
/* The RX module is not reset with the MCU. After a reset mid-transfer it can
 * still be inside an old Echo window, which corrupts the first measurements.
 * Wait until Echo has been low for RX_CALIB_QUIET_MS (max RX_CALIB_SETTLE_MS). */
#define RX_CALIB_QUIET_MS   150U
#define RX_CALIB_SETTLE_MS  1000U
static void wait_echo_quiet(void)
{
    uint32_t start = HAL_GetTick();
    uint32_t quiet_since = start;
    while ((HAL_GetTick() - start) < RX_CALIB_SETTLE_MS) {
        if (echo_high()) quiet_since = HAL_GetTick();
        else if ((HAL_GetTick() - quiet_since) >= RX_CALIB_QUIET_MS) return;
    }
}

static void rx_calibrate(void)
{
    uint32_t w[RX_CALIB_SAMPLES];
    uint8_t  n = 0;

    wait_echo_quiet();

    /* Keep only plausible windows (a reset or stray burst can give tiny or
     * zero widths) and take the median of those. */
    for (uint8_t i = 0; i < RX_CALIB_SAMPLES; i++) {
        uint32_t v = measure_no_echo_window();
        if (v < RX_CALIB_MIN_TIMEOUT_US) continue;
        uint8_t j = n++;
        while (j > 0 && w[j - 1] > v) { w[j] = w[j - 1]; j--; }   /* insertion sort */
        w[j] = v;
    }

    uint32_t median = (n > RX_CALIB_SAMPLES / 2U) ? w[n / 2U] : 0U;   /* need a majority */

    if (median >= RX_CALIB_MIN_TIMEOUT_US) {
        s_no_echo_us = median - RX_TIMEOUT_MARGIN_US;
#if RX_DEBUG
        log_printf("[RX] no-echo timeout %lu us (min %lu, max %lu), width threshold %lu us\r\n",
                   (unsigned long)median, (unsigned long)w[0],
                   (unsigned long)w[n - 1U], (unsigned long)s_no_echo_us);
#endif
    } else {
        s_no_echo_us = RX_NO_ECHO_THRESHOLD_US;
        log_printf("[RX] !!! no-echo calibration FAILED (%u of %u windows valid): noise on "
                   "the RX line at boot? Using default threshold %lu us\r\n",
                   (unsigned)n, (unsigned)RX_CALIB_SAMPLES, (unsigned long)s_no_echo_us);
    }
}

void rx_init(void)
{
    s_state = RX_IDLE;
    s_have_prev = false;
    s_dup_streak = 0;
    s_fifo_head = s_fifo_tail = 0;

    if (HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }

    rx_calibrate();

#if RX_TX_GATE
    s_tx_count_seen = g_tx_trig_count;
#endif
    s_t_edge_us = now_us();
    s_state = RX_WAIT_RISE;
    s_arm_ms = HAL_GetTick();
    trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
}

static void push_symbol(US_SYMBOL s, uint32_t width_us, uint32_t end_us)
{
    uint8_t next = (uint8_t)((s_fifo_head + 1U) % SYM_FIFO_LEN);
    if (next == s_fifo_tail) return;            /* full: drop */
    s_fifo[s_fifo_head].symbol = s;
    s_fifo[s_fifo_head].width_us = width_us;
    s_fifo[s_fifo_head].end_us = end_us;
    s_fifo_head = next;
}

static bool near(uint32_t gap_us, uint32_t width_ms)
{
    return gap_us >= (width_ms - US_SYMBOL_TOLERANCE) * 1000U &&
           gap_us <= (width_ms + US_SYMBOL_TOLERANCE) * 1000U;
}

static int classify_gap(uint32_t gap_us)
{
    if (near(gap_us, DOT_WIDTH))       return DOT;
    if (near(gap_us, DASH_WIDTH))      return DASH;
    if (near(gap_us, NEXT_CHAR_WIDTH)) return NEXT_CHAR;
    if (near(gap_us, SPACE_WIDTH))     return SPACE;
    return -1;
}

static void set_anchor(uint32_t fall)
{
    s_prev_fall_us = fall;
    s_have_prev = true;
    s_dup_streak = 0;
}

/* One finished Echo window. The burst's ARRIVAL time is the falling edge. */
static void process_echo(uint32_t rise, uint32_t fall)
{
    uint32_t width = fall - rise;

    if (width < RX_MIN_VALID_US) {
#if RX_DEBUG >= 2
        dbg("glitch", width, 0);
#endif
        return;
    }
    if (width >= s_no_echo_us) {                 /* module timeout, no burst */
#if RX_DEBUG >= 2
        static uint32_t last_timeout_ms;
        uint32_t now = HAL_GetTick();
        if ((now - last_timeout_ms) >= 1000U) {
            last_timeout_ms = now;
            dbg("timeout", width, 0);
        }
#endif
        return;
    }

#if RX_TX_GATE
    /* Unsigned subtraction: a fall before the trigger gives a huge value and
     * is rejected, and the TIM2 wrap is harmless. */
    if (g_tx_trig_count == s_tx_count_seen ||
        (uint32_t)(fall - g_last_tx_trig_us) > RX_TX_MATCH_US) {
        dbg("untx", width, (uint32_t)(fall - g_last_tx_trig_us));
        return;
    }
    s_tx_count_seen = g_tx_trig_count;           /* one burst per TX trigger */
#endif

    if (s_have_prev) {
        uint32_t gap = fall - s_prev_fall_us;

        if (gap < GAP_MIN_US) {                  /* ring-down / duplicate */
            if (++s_dup_streak > RX_MAX_DUP_STREAK) {
                s_have_prev = false;             /* noise train: forget anchor */
                s_dup_streak = 0;
                dbg("noise", width, gap);
            } else {
                dbg("dup", width, gap);
            }
            return;
        }
        int sym = (gap <= GAP_MAX_US) ? classify_gap(gap) : -1;
        if (sym >= 0) {
            push_symbol((US_SYMBOL)sym, gap, fall);
            dbg("SYM", width, gap);
            set_anchor(fall);                    /* chained: this end starts the next */
            return;
        }
        dbg("resync", width, gap);               /* bad gap: this is a new first */
    } else {
        dbg("first", width, 0);
    }

    set_anchor(fall);
}

void rx_listening_task(void)
{
    uint32_t now_ms = HAL_GetTick();

    if (s_state == RX_DONE) {
        uint32_t rise = s_t_rise_us;
        uint32_t fall = s_t_fall_us;
        s_state = RX_IDLE;                        /* ISR ignores edges until re-armed */
        process_echo(rise, fall);
    }

    /* Drop a first burst whose partner can no longer arrive. Runs after the
     * DONE check, so a fall captured while main was busy is paired first. */
    if (s_have_prev && (uint32_t)(now_us() - s_prev_fall_us) > ANCHOR_EXPIRE_US) {
        s_have_prev = false;
        s_dup_streak = 0;
        dbg("expire", 0, 0);
    }

    /* Timeouts: check-and-set with the capture IRQ masked, so an Echo edge
     * arriving in between cannot have its state overwritten. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_state == RX_WAIT_RISE && (now_ms - s_arm_ms) > RX_RISE_TIMEOUT_MS) {
        s_state = RX_IDLE;                        /* module ignored the trigger */
    } else if (s_state == RX_WAIT_FALL && (now_ms - s_arm_ms) > RX_STALL_TIMEOUT_MS) {
        s_state = RX_IDLE;
    }
    __set_PRIMASK(primask);

    /* Re-arm as soon as the line has been quiet for RX_REARM_DELAY_US. */
    if (s_state == RX_IDLE && !echo_high() &&
        (uint32_t)(now_us() - s_t_edge_us) >= RX_REARM_DELAY_US) {
        s_state = RX_WAIT_RISE;
        s_arm_ms = now_ms;
        trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
    }
}

bool rx_get_decoded(rx_decoded_t *out)
{
    if (s_fifo_head == s_fifo_tail || out == NULL) return false;
    *out = s_fifo[s_fifo_tail];
    s_fifo_tail = (uint8_t)((s_fifo_tail + 1U) % SYM_FIFO_LEN);
    return true;
}

bool rx_get_symbol(US_SYMBOL *symbol)
{
    rx_decoded_t d;
    if (symbol == NULL || !rx_get_decoded(&d)) return false;
    *symbol = d.symbol;
    return true;
}
