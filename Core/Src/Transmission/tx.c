#include "Transmission/tx.h"
#include "cmsis_os.h"
#include <stdbool.h>

#define TX_BUFFER_SIZE 64

// Symbols waiting to be sent, protected by tx_mutex
static morse_symbol_t tx_buffer[TX_BUFFER_SIZE];
static uint8_t tx_head = 0;
static uint8_t tx_count = 0;

osMutexDef(tx_mutex);
static osMutexId tx_mutex_id;

static void tx_task(void const *argument);
osThreadDef(tx_task, tx_task, osPriorityNormal, 0, 256);

// Read by rx_task in loopback mode
volatile uint32_t tx_last_pulse_us = 0;
volatile bool tx_running = false;

static bool pulse_sent = false;

void tx_init(void)
{
    HAL_GPIO_WritePin(TX_TRIG_GPIO_Port, TX_TRIG_Pin, GPIO_PIN_RESET);
    pulse_sent = false;
    tx_running = true;

    tx_mutex_id = osMutexCreate(osMutex(tx_mutex));
    if (tx_mutex_id == NULL) {
        Error_Handler();
    }
    if (osThreadCreate(osThread(tx_task), NULL) == NULL) {
        Error_Handler();
    }
}

void tx_send(morse_symbol_t symbol)
{
    osMutexWait(tx_mutex_id, osWaitForever);
    if (tx_count < TX_BUFFER_SIZE) {
        tx_buffer[(tx_head + tx_count) % TX_BUFFER_SIZE] = symbol;
        tx_count++;
    }
    osMutexRelease(tx_mutex_id);
}

// Takes the oldest symbol, returns false if there is none
static bool take_symbol(morse_symbol_t *symbol)
{
    bool found = false;

    osMutexWait(tx_mutex_id, osWaitForever);
    if (tx_count > 0) {
        *symbol = tx_buffer[tx_head];
        tx_head = (tx_head + 1) % TX_BUFFER_SIZE;
        tx_count--;
        found = true;
    }
    osMutexRelease(tx_mutex_id);
    return found;
}

static void send_pulse(void)
{
    tx_last_pulse_us = now_us();
    pulse_sent = true;
    trig_pulse(TX_TRIG_GPIO_Port, TX_TRIG_Pin);
}

// Sleeps while the target is far away so other tasks can run, then
// busy-waits the last few ms so the pulse is on time.
static void wait_until_us(uint32_t target_us)
{
    int32_t remaining_us = (int32_t)(target_us - now_us());
    while (remaining_us > 0) {
        if (remaining_us > TX_SLEEP_GUARD_US) {
            osDelay(1);
        }
        remaining_us = (int32_t)(target_us - now_us());
    }
}

static uint32_t symbol_period_ms(morse_symbol_t symbol)
{
    switch (symbol) {
        case DOT:       return DOT_PERIOD_MS;
        case DASH:      return DASH_PERIOD_MS;
        case NEXT_CHAR: return NEXT_CHAR_PERIOD_MS;
        case SPACE:     return SPACE_PERIOD_MS;
        default:        return 0;
    }
}

// A symbol is the time between two pulses. The end pulse of one symbol is
// also the start pulse of the next one, as long as the next symbol comes in
// time. Otherwise a new chain is started.
static void send_symbol(morse_symbol_t symbol)
{
    uint32_t period_us = symbol_period_ms(symbol) * 1000U;
    uint32_t break_us = TX_CHAIN_BREAK_MS * 1000U;
    uint32_t elapsed_us;

    if (period_us == 0) {
        return;
    }

    if (pulse_sent) {
        elapsed_us = now_us() - tx_last_pulse_us;
    } else {
        elapsed_us = UINT32_MAX;
    }

    if (elapsed_us > period_us - TX_LATE_MARGIN_US) {
        // Too late to continue the chain, start over. After a long silence,
        // send a sync pulse first so the receiver is listening when the start
        // pulse comes. The break is too long to be decoded as a symbol.
        if (elapsed_us >= break_us) {
            send_pulse();
        }
        wait_until_us(tx_last_pulse_us + break_us);
        send_pulse();
    }

    wait_until_us(tx_last_pulse_us + period_us);
    send_pulse();
}

static void tx_task(void const *argument)
{
    morse_symbol_t symbol;

    for (;;) {
        if (take_symbol(&symbol)) {
            send_symbol(symbol);
        } else {
            osDelay(1);
        }
    }
}
