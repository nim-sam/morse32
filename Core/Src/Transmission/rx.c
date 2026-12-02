#include "Transmission/rx.h"
#include "Transmission/tx.h"
#include "Decoder/morse_decoder.h"
#include "cmsis_os.h"

// The RX sensor is an HC-SR04 with its transmitter removed. After each
// trigger it raises Echo, then lowers it when it hears a burst or after its
// own no-signal timeout (~135 ms). The falling edge is the arrival time.
// The time between two bursts gives the symbol.

#define MIN_ECHO_US         150U     // shorter Echo pulses are electrical noise
#define REARM_DELAY_MS      2U       // let the sensor go idle before the next trigger
#define RISE_TIMEOUT_MS     5U       // trigger was ignored if Echo hasn't risen by then
#define STALL_TIMEOUT_MS    400U     // give up on an Echo that never falls
#define TX_MATCH_US         3000U    // loopback: our own burst arrives within this long of the pulse
#define MAX_DUPLICATES      2U       // more early bursts than this in a row means noise
#define DEFAULT_NO_ECHO_US  134000U  // used if calibration fails

#define CALIB_SAMPLES       5U
#define CALIB_MIN_US        5000U    // shorter windows were closed by noise
#define CALIB_MARGIN_US     1500U
#define CALIB_QUIET_MS      150U
#define CALIB_SETTLE_MS     1000U

// Accepted time between two bursts
#define GAP_MIN_US          ((DOT_PERIOD_MS - SYMBOL_TOLERANCE_MS) * 1000U)
#define GAP_MAX_US          ((SPACE_PERIOD_MS + SYMBOL_TOLERANCE_MS) * 1000U)

#define ECHO_SIGNAL         0x01     // sent to rx_task on every Echo edge

typedef enum {
    ECHO_IDLE,
    ECHO_WAIT_RISE,
    ECHO_WAIT_FALL,
    ECHO_DONE
} echo_state_t;

// Shared with the TIM2 interrupt
static volatile echo_state_t echo_state = ECHO_IDLE;
static volatile uint32_t rise_us;
static volatile uint32_t fall_us;
static osThreadId rx_task_id = NULL;

static uint32_t no_echo_us = DEFAULT_NO_ECHO_US;
static uint32_t prev_burst_us;
static bool has_prev_burst = false;
static uint8_t duplicate_count;

static void rx_task(void const *argument);
osThreadDef(rx_task, rx_task, osPriorityAboveNormal, 0, 512);

static bool echo_is_high(void)
{
    return HAL_GPIO_ReadPin(RX_ECHO_GPIO_Port, RX_ECHO_Pin) == GPIO_PIN_SET;
}

static void trigger(void)
{
    echo_state = ECHO_WAIT_RISE;
    trig_pulse(RX_TRIG_GPIO_Port, RX_TRIG_Pin);
}

// Records the edge time and wakes rx_task
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || htim->Channel != HAL_TIM_ACTIVE_CHANNEL_1) {
        return;
    }

    uint32_t time_us = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);

    if (echo_is_high()) {
        if (echo_state == ECHO_WAIT_RISE) {
            rise_us = time_us;
            echo_state = ECHO_WAIT_FALL;
        }
    } else {
        if (echo_state == ECHO_WAIT_FALL) {
            fall_us = time_us;
            echo_state = ECHO_DONE;
        }
    }

    if (rx_task_id != NULL) {
        osSignalSet(rx_task_id, ECHO_SIGNAL);
    }
}

// Triggers once and waits for the Echo window. Returns its width, or 0.
// Only used at boot, before the scheduler starts.
static uint32_t measure_no_echo_window(void)
{
    uint32_t start_ms = HAL_GetTick();
    uint32_t width_us;

    trigger();
    while (echo_state != ECHO_DONE) {
        if (HAL_GetTick() - start_ms > STALL_TIMEOUT_MS) {
            echo_state = ECHO_IDLE;
            return 0;
        }
    }
    width_us = fall_us - rise_us;
    echo_state = ECHO_IDLE;

    // HC-SR04 datasheet: at least 60 ms between triggers
    while (HAL_GetTick() - start_ms < 60U) {
    }
    return width_us;
}

// The sensor isn't reset with the MCU, so it may still be in an old Echo
// window. Wait until Echo has been low for a while.
static void wait_echo_quiet(void)
{
    uint32_t start_ms = HAL_GetTick();
    uint32_t quiet_since_ms = start_ms;

    while (HAL_GetTick() - start_ms < CALIB_SETTLE_MS) {
        if (echo_is_high()) {
            quiet_since_ms = HAL_GetTick();
        } else if (HAL_GetTick() - quiet_since_ms >= CALIB_QUIET_MS) {
            return;
        }
    }
}

// Measures the sensor's no-signal timeout while the TX board is silent.
// Echo windows shorter than that mean a burst was heard.
static void calibrate(void)
{
    uint32_t widths[CALIB_SAMPLES];
    uint8_t count = 0;

    wait_echo_quiet();

    for (uint8_t i = 0; i < CALIB_SAMPLES; i++) {
        uint32_t width_us = measure_no_echo_window();
        if (width_us >= CALIB_MIN_US) {
            widths[count] = width_us;
            count++;
        }
    }

    // Sort, then take the median
    for (uint8_t i = 0; i < count; i++) {
        for (uint8_t j = i + 1; j < count; j++) {
            if (widths[j] < widths[i]) {
                uint32_t temp = widths[i];
                widths[i] = widths[j];
                widths[j] = temp;
            }
        }
    }

    if (count > CALIB_SAMPLES / 2) {
        no_echo_us = widths[count / 2] - CALIB_MARGIN_US;
    } else {
        no_echo_us = DEFAULT_NO_ECHO_US;
        log_printf("[RX] calibration failed (%u of %u windows valid), using %lu us\r\n",
                   count, CALIB_SAMPLES, no_echo_us);
    }
}

void rx_init(void)
{
    echo_state = ECHO_IDLE;
    has_prev_burst = false;
    duplicate_count = 0;

    if (HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }

    calibrate();

    rx_task_id = osThreadCreate(osThread(rx_task), NULL);
    if (rx_task_id == NULL) {
        Error_Handler();
    }
}

static bool gap_matches(uint32_t gap_us, uint32_t period_ms)
{
    return gap_us >= (period_ms - SYMBOL_TOLERANCE_MS) * 1000U &&
           gap_us <= (period_ms + SYMBOL_TOLERANCE_MS) * 1000U;
}

static void remember_burst(uint32_t time_us)
{
    prev_burst_us = time_us;
    has_prev_burst = true;
    duplicate_count = 0;
}

// Turns a finished Echo window into a symbol, if it completes one
static void process_echo(uint32_t rise, uint32_t fall)
{
    uint32_t width_us = fall - rise;
    uint32_t gap_us;

    if (width_us < MIN_ECHO_US) {
        return;  // noise spike
    }
    if (width_us >= no_echo_us) {
        return;  // sensor timed out, nothing heard
    }

    // Loopback: anything that doesn't follow one of our own pulses is noise
    if (tx_running && fall - tx_last_pulse_us > TX_MATCH_US) {
        return;
    }

    if (!has_prev_burst) {
        remember_burst(fall);
        return;
    }

    gap_us = fall - prev_burst_us;

    if (gap_us < GAP_MIN_US) {
        // Echo or reflection of the previous burst
        duplicate_count++;
        if (duplicate_count > MAX_DUPLICATES) {
            has_prev_burst = false;
            duplicate_count = 0;
        }
        return;
    }

    if (gap_us <= GAP_MAX_US) {
        if (gap_matches(gap_us, DOT_PERIOD_MS)) {
            morse_decoder_push(DOT);
        } else if (gap_matches(gap_us, DASH_PERIOD_MS)) {
            morse_decoder_push(DASH);
        } else if (gap_matches(gap_us, NEXT_CHAR_PERIOD_MS)) {
            morse_decoder_push(NEXT_CHAR);
        } else if (gap_matches(gap_us, SPACE_PERIOD_MS)) {
            morse_decoder_push(SPACE);
        }
    }

    // This burst ends one symbol and starts the next one. A gap longer than
    // any symbol means the chain was broken, so this burst starts a new one.
    remember_burst(fall);
}

// Triggers the sensor, sleeps until the interrupt reports the Echo edges
// (or a timeout), handles the result and triggers again.
static void rx_task(void const *argument)
{
    uint32_t start_ms;

    for (;;) {
        while (echo_is_high()) {
            osDelay(1);
        }

        trigger();
        start_ms = HAL_GetTick();

        while (echo_state == ECHO_WAIT_RISE && HAL_GetTick() - start_ms < RISE_TIMEOUT_MS) {
            osSignalWait(ECHO_SIGNAL, RISE_TIMEOUT_MS);
        }
        while (echo_state == ECHO_WAIT_FALL && HAL_GetTick() - start_ms < STALL_TIMEOUT_MS) {
            osSignalWait(ECHO_SIGNAL, STALL_TIMEOUT_MS);
        }

        if (echo_state == ECHO_DONE) {
            process_echo(rise_us, fall_us);
        }
        echo_state = ECHO_IDLE;

        osDelay(REARM_DELAY_MS);
    }
}
