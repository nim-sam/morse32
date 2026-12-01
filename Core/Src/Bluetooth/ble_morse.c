/**
  * BLE output for decoded Morse letters. See ble_morse.h.
  *
  * GAP peripheral advertising as DEVICE_NAME, with one NUS service:
  *   TX 6E400003-... notify  (board -> phone, one letter per notification)
  *   RX 6E400002-... write   (phone -> board, ignored)
  * Letters wait in a ring buffer until a phone is connected AND has enabled
  * notifications on TX, so nothing typed before connecting is lost.
  */
#include "Bluetooth/ble_morse.h"
#include "Bluetooth/bluenrg_ms.h"
#include "main.h"
#include <string.h>

#define DEVICE_NAME  "Morse"

/* UUIDs are little-endian (LSB first) */
static const uint8_t NUS_SERVICE_UUID[16] = {
  0x9E,0xCA,0xDC,0x24,0x0E,0xE5,0xA9,0xE0,0x93,0xF3,0xA3,0xB5,0x01,0x00,0x40,0x6E };
static const uint8_t NUS_RX_UUID[16] = {
  0x9E,0xCA,0xDC,0x24,0x0E,0xE5,0xA9,0xE0,0x93,0xF3,0xA3,0xB5,0x02,0x00,0x40,0x6E };
static const uint8_t NUS_TX_UUID[16] = {
  0x9E,0xCA,0xDC,0x24,0x0E,0xE5,0xA9,0xE0,0x93,0xF3,0xA3,0xB5,0x03,0x00,0x40,0x6E };

static uint16_t nus_service_handle, nus_tx_handle, nus_rx_handle;
static volatile uint8_t connected;
static volatile uint8_t subscribed;
static volatile uint8_t need_advert;

/* Last non-zero status, handy to watch in the debugger */
volatile int ble_morse_last_error;

#define QUEUE_SIZE 64  /* power of 2 */
static volatile char    queue[QUEUE_SIZE];
static volatile uint8_t q_head, q_tail;

void BLE_Morse_SendLetter(char c)
{
  uint8_t next = (uint8_t)((q_head + 1) & (QUEUE_SIZE - 1));
  if (next == q_tail) return;  /* full: drop newest */
  queue[q_head] = c;
  q_head = next;
}

uint8_t BLE_Morse_IsConnected(void)  { return connected; }
uint8_t BLE_Morse_IsSubscribed(void) { return subscribed; }

static void on_attribute_modified(const uint8_t *p, uint8_t plen)
{
  /* p: conn_handle(2) attr_handle(2) data_len(1) [offset(2) on fw 7.x] data */
  if (plen < 5) return;
  uint16_t attr = (uint16_t)(p[2] | (p[3] << 8));
  uint8_t dlen = p[4];
  const uint8_t *data = (plen >= 7 + dlen) ? &p[7] : &p[5];

  if (attr == nus_tx_handle + 2 && dlen >= 1) {  /* TX CCCD */
    subscribed = (data[0] & 0x01) ? 1 : 0;
  }
  /* writes to RX (nus_rx_handle + 1) are ignored */
}

static void on_event(const uint8_t *evt, uint16_t len)
{
  uint8_t code = evt[0];
  uint8_t plen = evt[1];
  const uint8_t *p = evt + 2;
  (void)len;

  switch (code) {
  case BNRG_EVT_DISCONN_COMPLETE:
    connected = 0;
    subscribed = 0;
    need_advert = 1;
    break;
  case BNRG_EVT_LE_META:
    if (plen >= 2 && p[0] == BNRG_EVT_LE_CONN_COMPLETE) {
      if (p[1] == 0x00) connected = 1;
      else need_advert = 1;  /* connection attempt failed */
    }
    break;
  case BNRG_EVT_VENDOR:
    if (plen >= 2 && (uint16_t)(p[0] | (p[1] << 8)) == BNRG_VEVT_GATT_ATTR_MODIFIED)
      on_attribute_modified(p + 2, (uint8_t)(plen - 2));
    break;
  default:
    break;
  }
}

static int check(int st)
{
  if (st != BNRG_STATUS_SUCCESS) ble_morse_last_error = st;
  return st;
}

static void start_advertising(void)
{
  /* Scan response carries the NUS UUID so UART apps can filter for us */
  uint8_t scan_resp[18];
  scan_resp[0] = 17;    /* length */
  scan_resp[1] = 0x07;  /* complete list of 128-bit service UUIDs */
  memcpy(&scan_resp[2], NUS_SERVICE_UUID, 16);
  check(BNRG_SetScanResponse(sizeof scan_resp, scan_resp));

  /* 100-200 ms advertising interval (units of 0.625 ms) */
  if (check(BNRG_SetDiscoverable(DEVICE_NAME, 0x00A0, 0x0140)) == BNRG_STATUS_SUCCESS)
    need_advert = 0;
}

int BLE_Morse_Init(void)
{
  uint16_t gap_svc, name_char, appearance_char;
  int st;

  connected = 0;
  subscribed = 0;
  need_advert = 1;

  if ((st = check(BNRG_Init(on_event))) != 0) return st;

  /* Public address from the chip UID so several boards don't collide.
     Stored LSB first; the top three bytes are ST's prefix 02:80:E1. */
  uint32_t uid = HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2();
  uint8_t bdaddr[6] = { (uint8_t)uid, (uint8_t)(uid >> 8), (uint8_t)(uid >> 16),
                        0xE1, 0x80, 0x02 };
  if ((st = check(BNRG_WriteConfigData(0x00, 6, bdaddr))) != 0) return st;

  if ((st = check(BNRG_GattInit())) != 0) return st;
  if ((st = check(BNRG_GapInitPeripheral(sizeof(DEVICE_NAME) - 1,
                                         &gap_svc, &name_char, &appearance_char))) != 0) return st;
  check(BNRG_GattUpdateChar(gap_svc, name_char, 0, sizeof(DEVICE_NAME) - 1,
                            (const uint8_t *)DEVICE_NAME));
  check(BNRG_SetTxPower(1, 4));

  /* service(1) + TX decl/value/CCCD(3) + RX decl/value(2) = 6, ask for 7 */
  if ((st = check(BNRG_GattAddService128(NUS_SERVICE_UUID, 7, &nus_service_handle))) != 0) return st;
  if ((st = check(BNRG_GattAddChar128(nus_service_handle, NUS_TX_UUID, 20,
                                      BNRG_CHAR_PROP_NOTIFY, 0, &nus_tx_handle))) != 0) return st;
  if ((st = check(BNRG_GattAddChar128(nus_service_handle, NUS_RX_UUID, 20,
                                      BNRG_CHAR_PROP_WRITE | BNRG_CHAR_PROP_WRITE_NO_RESP,
                                      BNRG_GATT_NOTIFY_ATTR_WRITE, &nus_rx_handle))) != 0) return st;

  start_advertising();
  return 0;
}

void BLE_Morse_Process(void)
{
  BNRG_Poll();

  if (!connected && need_advert) start_advertising();

  while (connected && subscribed && q_tail != q_head) {
    uint8_t c = (uint8_t)queue[q_tail];
    int st = BNRG_GattUpdateChar(nus_service_handle, nus_tx_handle, 0, 1, &c);
    if (st != BNRG_STATUS_SUCCESS) {   /* usually 0x64: buffers full */
      ble_morse_last_error = st;
      break;                           /* keep the letter, retry next pass */
    }
    q_tail = (uint8_t)((q_tail + 1) & (QUEUE_SIZE - 1));
  }
}

#ifdef BLE_MORSE_USE_FREERTOS
#include "cmsis_os.h"
#include "Transmission/common.h"   /* FEEDBACK_LED_PORT / _PIN */

/* Status LED blink half-periods (ms) */
#define LED_ERROR_MS   100U   /* fast blink: init failed */
#define LED_ADVERT_MS  500U   /* slow blink: advertising, no phone */

/* FEEDBACK_LED shows the BLE state: solid while a phone is connected,
   slow blink while advertising, fast blink if init failed. */
static void update_status_led(int init_status)
{
  static uint32_t last_toggle;

  if (init_status == 0 && connected) {
    HAL_GPIO_WritePin(FEEDBACK_LED_PORT, FEEDBACK_LED_PIN, GPIO_PIN_SET);
    return;
  }

  uint32_t half_period = (init_status != 0) ? LED_ERROR_MS : LED_ADVERT_MS;
  if (HAL_GetTick() - last_toggle >= half_period) {
    last_toggle = HAL_GetTick();
    HAL_GPIO_TogglePin(FEEDBACK_LED_PORT, FEEDBACK_LED_PIN);
  }
}

/* Same logic as the main loop, run from one task. Wake it early from the
   EXTI callback with vTaskNotifyGiveFromISR() if latency matters. */
void BLE_Morse_Task(void const *arg)
{
  (void)arg;
  int init_status = BLE_Morse_Init();
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
    BLE_Morse_Process();
    update_status_led(init_status);
  }
}
#endif
