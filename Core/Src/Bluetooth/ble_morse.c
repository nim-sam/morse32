#include "Bluetooth/ble_morse.h"
#include "Bluetooth/bluenrg_ms.h"
#include "main.h"
#include "cmsis_os.h"
#include <string.h>

#define DEVICE_NAME      "Morse"
#define CHAR_QUEUE_SIZE  64

#define LED_ERROR_MS     100U  // fast blink: init failed
#define LED_ADVERT_MS    500U  // slow blink: waiting for a phone

// Nordic UART Service UUIDs, least significant byte first
static const uint8_t NUS_SERVICE_UUID[16] = {
    0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E };
static const uint8_t NUS_RX_UUID[16] = {
    0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x02, 0x00, 0x40, 0x6E };
static const uint8_t NUS_TX_UUID[16] = {
    0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x03, 0x00, 0x40, 0x6E };

static uint16_t service_handle;
static uint16_t tx_char_handle;
static uint16_t rx_char_handle;

static volatile uint8_t connected;
static volatile uint8_t subscribed;  // phone has turned on notifications
static volatile uint8_t need_advertising;

volatile int ble_morse_last_error;  // watch in the debugger

static void ble_task(void const *argument);
// Below tx_task: it busy-waits on the module, which would make pulses late
osThreadDef(ble_task, ble_task, osPriorityBelowNormal, 0, 512);

// Letters wait here until a phone is connected and subscribed
static volatile char char_queue[CHAR_QUEUE_SIZE];
static volatile uint8_t queue_head;
static volatile uint8_t queue_tail;

void ble_morse_send_char(char c)
{
    uint8_t next = (queue_head + 1) % CHAR_QUEUE_SIZE;
    if (next == queue_tail) {
        return;  // full
    }
    char_queue[queue_head] = c;
    queue_head = next;
}

static void on_attribute_modified(const uint8_t *params, uint8_t params_len)
{
    // conn_handle(2) attr_handle(2) data_len(1) [offset(2)] data
    uint16_t attr_handle;
    uint8_t data_len;
    const uint8_t *data;

    if (params_len < 5) {
        return;
    }
    attr_handle = params[2] | (params[3] << 8);
    data_len = params[4];
    if (params_len >= 7 + data_len) {
        data = &params[7];
    } else {
        data = &params[5];
    }

    // The TX characteristic's notification setting is at handle + 2
    if (attr_handle == tx_char_handle + 2 && data_len >= 1) {
        subscribed = data[0] & 0x01;
    }
}

static void on_event(const uint8_t *evt)
{
    uint8_t code = evt[0];
    uint8_t params_len = evt[1];
    const uint8_t *params = evt + 2;

    if (code == EVT_DISCONN_COMPLETE) {
        connected = 0;
        subscribed = 0;
        need_advertising = 1;
    } else if (code == EVT_LE_META && params_len >= 2 && params[0] == EVT_LE_CONN_COMPLETE) {
        if (params[1] == 0x00) {
            connected = 1;
        } else {
            need_advertising = 1;
        }
    } else if (code == EVT_VENDOR && params_len >= 2 &&
               (params[0] | (params[1] << 8)) == VEVT_GATT_ATTR_MODIFIED) {
        on_attribute_modified(params + 2, params_len - 2);
    }
}

static int check(int status)
{
    if (status != BLUENRG_SUCCESS) {
        ble_morse_last_error = status;
    }
    return status;
}

static void start_advertising(void)
{
    // Scan response with the service UUID, so UART apps can find the board
    uint8_t scan_response[18];
    scan_response[0] = 17;
    scan_response[1] = 0x07;  // complete list of 128-bit service UUIDs
    memcpy(&scan_response[2], NUS_SERVICE_UUID, 16);
    check(bluenrg_set_scan_response(18, scan_response));

    // Advertise every 100-200 ms (units of 0.625 ms)
    if (check(bluenrg_set_discoverable(DEVICE_NAME, 0x00A0, 0x0140)) == BLUENRG_SUCCESS) {
        need_advertising = 0;
    }
}

static int setup_module(void)
{
    uint16_t gap_service_handle;
    uint16_t name_char_handle;
    uint16_t appearance_char_handle;
    uint8_t address[6];
    uint32_t uid;

    connected = 0;
    subscribed = 0;
    need_advertising = 1;

    if (check(bluenrg_init(on_event)) != 0) {
        return -1;
    }

    // Address built from the chip's unique ID, with ST's prefix 02:80:E1
    uid = HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2();
    address[0] = uid & 0xFF;
    address[1] = (uid >> 8) & 0xFF;
    address[2] = (uid >> 16) & 0xFF;
    address[3] = 0xE1;
    address[4] = 0x80;
    address[5] = 0x02;
    if (check(bluenrg_write_config(0x00, 6, address)) != 0) {
        return -1;
    }

    if (check(bluenrg_gatt_init()) != 0) {
        return -1;
    }
    if (check(bluenrg_gap_init(strlen(DEVICE_NAME), &gap_service_handle,
                               &name_char_handle, &appearance_char_handle)) != 0) {
        return -1;
    }
    check(bluenrg_update_char(gap_service_handle, name_char_handle, 0,
                              strlen(DEVICE_NAME), (const uint8_t *)DEVICE_NAME));
    check(bluenrg_set_tx_power(1, 4));

    if (check(bluenrg_add_service(NUS_SERVICE_UUID, 7, &service_handle)) != 0) {
        return -1;
    }
    if (check(bluenrg_add_char(service_handle, NUS_TX_UUID, 20, CHAR_PROP_NOTIFY,
                               0, &tx_char_handle)) != 0) {
        return -1;
    }
    if (check(bluenrg_add_char(service_handle, NUS_RX_UUID, 20,
                               CHAR_PROP_WRITE | CHAR_PROP_WRITE_NO_RESP,
                               GATT_NOTIFY_ATTR_WRITE, &rx_char_handle)) != 0) {
        return -1;
    }

    start_advertising();
    return 0;
}

static void ble_process(void)
{
    bluenrg_poll();

    if (!connected && need_advertising) {
        start_advertising();
    }

    while (connected && subscribed && queue_tail != queue_head) {
        uint8_t c = char_queue[queue_tail];
        int status = bluenrg_update_char(service_handle, tx_char_handle, 0, 1, &c);
        if (status != BLUENRG_SUCCESS) {
            // Usually the module's buffers are full: try again next time
            ble_morse_last_error = status;
            break;
        }
        queue_tail = (queue_tail + 1) % CHAR_QUEUE_SIZE;
    }
}

// LED2: on = phone connected, slow blink = advertising, fast blink = init failed
static void update_led(int init_ok)
{
    static uint32_t last_toggle_ms;
    uint32_t blink_ms;

    if (init_ok && connected) {
        HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_SET);
        return;
    }

    if (init_ok) {
        blink_ms = LED_ADVERT_MS;
    } else {
        blink_ms = LED_ERROR_MS;
    }
    if (HAL_GetTick() - last_toggle_ms >= blink_ms) {
        last_toggle_ms = HAL_GetTick();
        HAL_GPIO_TogglePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);
    }
}

void ble_morse_init(void)
{
    if (osThreadCreate(osThread(ble_task), NULL) == NULL) {
        Error_Handler();
    }
}

// Sets up the module here rather than in ble_morse_init(), because setup
// waits on the HAL tick, which only runs once the scheduler has started.
static void ble_task(void const *argument)
{
    int init_ok = (setup_module() == 0);

    for (;;) {
        osDelay(20);
        if (init_ok) {
            ble_process();
        }
        update_led(init_ok);
    }
}
