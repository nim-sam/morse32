/**
  * Minimal BlueNRG-MS (SPBTLE-RF) host driver. See bluenrg_ms.h.
  *
  * SPI protocol (BlueNRG-MS, mode 0, <= 8 MHz):
  *   write: CS low, send {0x0A,0,0,0,0}; reply[0] == 0x02 means ready and
  *          reply[1] is the free write buffer size; then send the packet.
  *   read:  CS low, send {0x0B,0,0,0,0}; reply[3..4] is the number of bytes
  *          waiting; clock them out with 0xFF.
  * The module raises BLE_IRQ (PE6) while it has data for us.
  *
  * Unlike ST's X-CUBE-BLE1, SPI is never touched from the interrupt: the
  * EXTI only sets a flag and BNRG_Poll() does the reads. That keeps the
  * same code usable from a FreeRTOS task later.
  */
#include "Bluetooth/bluenrg_ms.h"
#include "main.h"
#include <string.h>

extern SPI_HandleTypeDef hspi3;

#define SPI_TIMEOUT_MS       10
#define WRITE_READY_TIMEOUT  100
#define CMD_TIMEOUT_MS       1000
#define HAL_INIT_TIMEOUT_MS  1000

#define HCI_COMMAND_PKT      0x01
#define HCI_EVENT_PKT        0x04
#define HCI_EVT_CMD_COMPLETE 0x0E
#define HCI_EVT_CMD_STATUS   0x0F

static BNRG_EventCb user_cb;
static volatile uint8_t irq_flag;
static volatile uint8_t hal_ready;

static uint8_t tx_buf[BNRG_MAX_PACKET];
static uint8_t rx_buf[BNRG_MAX_PACKET];
static uint8_t ff_buf[BNRG_MAX_PACKET];
static uint8_t dummy_buf[BNRG_MAX_PACKET];

/* Pending command state, filled in by handle_event() */
static uint16_t pending_opcode;
static volatile uint8_t pending_done;
static int pending_status;
static uint8_t *pending_ret;
static uint8_t pending_ret_len;

static inline void cs_low(void)  { HAL_GPIO_WritePin(BLE_CS_GPIO_Port, BLE_CS_Pin, GPIO_PIN_RESET); }
static inline void cs_high(void) { HAL_GPIO_WritePin(BLE_CS_GPIO_Port, BLE_CS_Pin, GPIO_PIN_SET); }
static inline uint8_t irq_high(void)
{
  return HAL_GPIO_ReadPin(BLE_IRQ_GPIO_Port, BLE_IRQ_Pin) == GPIO_PIN_SET;
}

static inline void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline uint16_t get16(const uint8_t *p)   { return (uint16_t)(p[0] | (p[1] << 8)); }

static int spi_write(const uint8_t *buf, uint16_t len)
{
  uint8_t hdr_m[5] = { 0x0A, 0, 0, 0, 0 };
  uint8_t hdr_s[5];
  uint32_t t0 = HAL_GetTick();

  for (;;) {
    cs_low();
    HAL_SPI_TransmitReceive(&hspi3, hdr_m, hdr_s, 5, SPI_TIMEOUT_MS);
    if (hdr_s[0] == 0x02 && hdr_s[1] >= len) {
      HAL_SPI_TransmitReceive(&hspi3, (uint8_t *)buf, dummy_buf, len, SPI_TIMEOUT_MS);
      cs_high();
      return 0;
    }
    cs_high();
    if (HAL_GetTick() - t0 > WRITE_READY_TIMEOUT) return BNRG_ERR_TRANSPORT;
    for (volatile int i = 0; i < 200; i++) { }  /* let the module wake up */
  }
}

static uint16_t spi_read(uint8_t *buf, uint16_t size)
{
  uint8_t hdr_m[5] = { 0x0B, 0, 0, 0, 0 };
  uint8_t hdr_s[5];
  uint16_t n = 0;

  cs_low();
  HAL_SPI_TransmitReceive(&hspi3, hdr_m, hdr_s, 5, SPI_TIMEOUT_MS);
  if (hdr_s[0] == 0x02) {
    n = get16(&hdr_s[3]);
    if (n > size) n = size;
    if (n > 0) HAL_SPI_TransmitReceive(&hspi3, ff_buf, buf, n, SPI_TIMEOUT_MS);
  }
  cs_high();
  return n;
}

static void handle_event(const uint8_t *evt, uint16_t len)
{
  if (len < 2) return;
  uint8_t code = evt[0];
  uint8_t plen = evt[1];
  const uint8_t *p = evt + 2;
  if (plen > len - 2) plen = (uint8_t)(len - 2);

  if (code == HCI_EVT_CMD_COMPLETE && plen >= 4 && pending_opcode &&
      get16(&p[1]) == pending_opcode) {
    pending_status = p[3];
    if (pending_ret) {
      uint8_t n = (uint8_t)(plen - 4);
      if (n > pending_ret_len) n = pending_ret_len;
      memcpy(pending_ret, &p[4], n);
    }
    pending_done = 1;
    return;
  }
  if (code == HCI_EVT_CMD_STATUS && plen >= 4 && pending_opcode &&
      get16(&p[2]) == pending_opcode) {
    pending_status = p[0];
    pending_done = 1;
    return;
  }
  if (code == BNRG_EVT_VENDOR && plen >= 2 && get16(p) == BNRG_VEVT_HAL_INITIALIZED) {
    hal_ready = 1;
  }
  if (user_cb) user_cb(evt, (uint16_t)(plen + 2));
}

void BNRG_Poll(void)
{
  irq_flag = 0;
  while (irq_high()) {
    uint16_t n = spi_read(rx_buf, sizeof rx_buf);
    if (n == 0) break;  /* not ready yet, try again next poll */
    if (rx_buf[0] == HCI_EVENT_PKT && n >= 3) handle_event(&rx_buf[1], (uint16_t)(n - 1));
  }
}

void BNRG_IrqCallback(void) { irq_flag = 1; }
uint8_t BNRG_IrqPending(void) { return irq_flag; }

int BNRG_Init(BNRG_EventCb cb)
{
  memset(ff_buf, 0xFF, sizeof ff_buf);
  user_cb = cb;
  hal_ready = 0;
  pending_opcode = 0;

  cs_high();
  HAL_GPIO_WritePin(BLE_RST_GPIO_Port, BLE_RST_Pin, GPIO_PIN_RESET);
  HAL_Delay(5);
  HAL_GPIO_WritePin(BLE_RST_GPIO_Port, BLE_RST_Pin, GPIO_PIN_SET);

  /* After reset the module sends EVT_BLUE_HAL_INITIALIZED */
  uint32_t t0 = HAL_GetTick();
  while (!hal_ready) {
    BNRG_Poll();
    if (HAL_GetTick() - t0 > HAL_INIT_TIMEOUT_MS) return BNRG_ERR_TIMEOUT;
  }
  return 0;
}

int BNRG_Command(uint16_t opcode, const uint8_t *params, uint8_t plen,
                 uint8_t *ret, uint8_t ret_len)
{
  if ((uint16_t)plen + 4 > sizeof tx_buf) return BNRG_ERR_PARAM;

  tx_buf[0] = HCI_COMMAND_PKT;
  put16(&tx_buf[1], opcode);
  tx_buf[3] = plen;
  if (plen) memcpy(&tx_buf[4], params, plen);

  pending_opcode = opcode;
  pending_done = 0;
  pending_status = BNRG_ERR_TIMEOUT;
  pending_ret = ret;
  pending_ret_len = ret_len;

  if (spi_write(tx_buf, (uint16_t)(plen + 4)) != 0) {
    pending_opcode = 0;
    return BNRG_ERR_TRANSPORT;
  }

  uint32_t t0 = HAL_GetTick();
  while (!pending_done) {
    BNRG_Poll();
    if (HAL_GetTick() - t0 > CMD_TIMEOUT_MS) break;
  }
  pending_opcode = 0;
  pending_ret = NULL;
  return pending_done ? pending_status : BNRG_ERR_TIMEOUT;
}

/* ---- ACI wrappers ------------------------------------------------------- */

#define OP_HAL_WRITE_CONFIG_DATA  0xFC0C
#define OP_HAL_SET_TX_POWER       0xFC0F
#define OP_GAP_SET_DISCOVERABLE   0xFC83
#define OP_GAP_INIT               0xFC8A
#define OP_GATT_INIT              0xFD01
#define OP_GATT_ADD_SERV          0xFD02
#define OP_GATT_ADD_CHAR          0xFD04
#define OP_GATT_UPDATE_CHAR       0xFD06
#define OP_LE_SET_SCAN_RESP_DATA  0x2009

int BNRG_WriteConfigData(uint8_t offset, uint8_t len, const uint8_t *val)
{
  uint8_t p[2 + 32];
  if (len > 32) return BNRG_ERR_PARAM;
  p[0] = offset;
  p[1] = len;
  memcpy(&p[2], val, len);
  return BNRG_Command(OP_HAL_WRITE_CONFIG_DATA, p, (uint8_t)(2 + len), NULL, 0);
}

int BNRG_SetTxPower(uint8_t high_power, uint8_t pa_level)
{
  uint8_t p[2] = { high_power, pa_level };
  return BNRG_Command(OP_HAL_SET_TX_POWER, p, sizeof p, NULL, 0);
}

int BNRG_GattInit(void)
{
  return BNRG_Command(OP_GATT_INIT, NULL, 0, NULL, 0);
}

int BNRG_GapInitPeripheral(uint8_t name_len, uint16_t *svc_handle,
                           uint16_t *name_char_handle, uint16_t *appearance_char_handle)
{
  uint8_t p[3] = { 0x01 /* peripheral */, 0x00 /* no privacy */, name_len };
  uint8_t r[6] = { 0 };
  int st = BNRG_Command(OP_GAP_INIT, p, sizeof p, r, sizeof r);
  if (svc_handle) *svc_handle = get16(&r[0]);
  if (name_char_handle) *name_char_handle = get16(&r[2]);
  if (appearance_char_handle) *appearance_char_handle = get16(&r[4]);
  return st;
}

int BNRG_GattAddService128(const uint8_t uuid[16], uint8_t max_records, uint16_t *handle)
{
  uint8_t p[19];
  uint8_t r[2] = { 0 };
  p[0] = 0x02;            /* 128-bit UUID */
  memcpy(&p[1], uuid, 16);
  p[17] = 0x01;           /* primary service */
  p[18] = max_records;
  int st = BNRG_Command(OP_GATT_ADD_SERV, p, sizeof p, r, sizeof r);
  if (handle) *handle = get16(r);
  return st;
}

int BNRG_GattAddChar128(uint16_t svc_handle, const uint8_t uuid[16], uint8_t max_len,
                        uint8_t props, uint8_t evt_mask, uint16_t *handle)
{
  uint8_t p[25];
  uint8_t r[2] = { 0 };
  put16(&p[0], svc_handle);
  p[2] = 0x02;            /* 128-bit UUID */
  memcpy(&p[3], uuid, 16);
  p[19] = max_len;
  p[20] = props;
  p[21] = 0x00;           /* no security permissions */
  p[22] = evt_mask;
  p[23] = 16;             /* encryption key size */
  p[24] = 1;              /* variable length */
  int st = BNRG_Command(OP_GATT_ADD_CHAR, p, sizeof p, r, sizeof r);
  if (handle) *handle = get16(r);
  return st;
}

int BNRG_GattUpdateChar(uint16_t svc_handle, uint16_t char_handle,
                        uint8_t offset, uint8_t len, const uint8_t *val)
{
  uint8_t p[6 + 20];
  if (len > 20) return BNRG_ERR_PARAM;
  put16(&p[0], svc_handle);
  put16(&p[2], char_handle);
  p[4] = offset;
  p[5] = len;
  memcpy(&p[6], val, len);
  return BNRG_Command(OP_GATT_UPDATE_CHAR, p, (uint8_t)(6 + len), NULL, 0);
}

int BNRG_SetScanResponse(uint8_t len, const uint8_t *data)
{
  uint8_t p[32] = { 0 };
  if (len > 31) return BNRG_ERR_PARAM;
  p[0] = len;
  if (len) memcpy(&p[1], data, len);
  return BNRG_Command(OP_LE_SET_SCAN_RESP_DATA, p, sizeof p, NULL, 0);
}

int BNRG_SetDiscoverable(const char *name, uint16_t adv_int_min, uint16_t adv_int_max)
{
  uint8_t p[40];
  uint8_t i = 0;
  size_t name_len = strlen(name);
  if (name_len > 20) return BNRG_ERR_PARAM;

  p[i++] = 0x00;                       /* ADV_IND, connectable undirected */
  put16(&p[i], adv_int_min); i += 2;
  put16(&p[i], adv_int_max); i += 2;
  p[i++] = 0x00;                       /* public address */
  p[i++] = 0x00;                       /* no whitelist */
  p[i++] = (uint8_t)(name_len + 1);    /* AD type byte + name */
  p[i++] = 0x09;                       /* AD_TYPE_COMPLETE_LOCAL_NAME */
  memcpy(&p[i], name, name_len); i += (uint8_t)name_len;
  p[i++] = 0;                          /* no service UUID list */
  put16(&p[i], 0); i += 2;             /* slave conn interval min: none */
  put16(&p[i], 0); i += 2;             /* slave conn interval max: none */
  return BNRG_Command(OP_GAP_SET_DISCOVERABLE, p, i, NULL, 0);
}
