/**
  * Minimal BlueNRG-MS (SPBTLE-RF) host driver: SPI transport + the few
  * HCI/ACI commands the Morse NUS service needs.
  *
  * Draft for bring-up on B-L4S5I-IOT01A. Not thread-safe: call everything
  * from one context (main loop or a single BLE task). Only BNRG_IrqCallback()
  * may be called from an interrupt.
  */
#ifndef BLUENRG_MS_H
#define BLUENRG_MS_H

#include <stdint.h>

#define BNRG_MAX_PACKET          128

/* Status codes returned by the module (subset) */
#define BNRG_STATUS_SUCCESS      0x00
#define BNRG_STATUS_INSUFF_RES   0x64  /* TX buffers full, retry later */

/* Driver errors (negative so they never clash with module status codes) */
#define BNRG_ERR_TRANSPORT       (-1)  /* module never became ready on SPI */
#define BNRG_ERR_TIMEOUT         (-2)  /* no Command Complete/Status */
#define BNRG_ERR_PARAM           (-3)

/* GATT characteristic properties */
#define BNRG_CHAR_PROP_READ           0x02
#define BNRG_CHAR_PROP_WRITE_NO_RESP  0x04
#define BNRG_CHAR_PROP_WRITE          0x08
#define BNRG_CHAR_PROP_NOTIFY         0x10

/* GATT event mask */
#define BNRG_GATT_NOTIFY_ATTR_WRITE   0x01

/* HCI event codes */
#define BNRG_EVT_DISCONN_COMPLETE     0x05
#define BNRG_EVT_LE_META              0x3E
#define BNRG_EVT_LE_CONN_COMPLETE     0x01  /* LE meta subevent */
#define BNRG_EVT_VENDOR               0xFF

/* Vendor event codes */
#define BNRG_VEVT_HAL_INITIALIZED     0x0001
#define BNRG_VEVT_GATT_ATTR_MODIFIED  0x0C01

/**
  * Called for every HCI event that is not the reply to a pending command.
  * evt[0] = event code, evt[1] = parameter length, evt + 2 = parameters.
  * Runs in the caller's context of BNRG_Poll(); only set flags here, do not
  * send commands.
  */
typedef void (*BNRG_EventCb)(const uint8_t *evt, uint16_t len);

int  BNRG_Init(BNRG_EventCb cb);   /* hardware reset + wait for HAL init; 0 = ok */
void BNRG_Poll(void);              /* read and dispatch all pending events */
void BNRG_IrqCallback(void);       /* call from HAL_GPIO_EXTI_Callback for BLE_IRQ */
uint8_t BNRG_IrqPending(void);     /* 1 if the module raised IRQ since last poll */

/* Raw HCI command. Returns module status (>= 0) or a BNRG_ERR_* value. */
int BNRG_Command(uint16_t opcode, const uint8_t *params, uint8_t plen,
                 uint8_t *ret, uint8_t ret_len);

/* ACI wrappers (BlueNRG-MS 7.x / IDB05A1 parameter layout) */
int BNRG_WriteConfigData(uint8_t offset, uint8_t len, const uint8_t *val);
int BNRG_SetTxPower(uint8_t high_power, uint8_t pa_level);
int BNRG_GattInit(void);
int BNRG_GapInitPeripheral(uint8_t name_len, uint16_t *svc_handle,
                           uint16_t *name_char_handle, uint16_t *appearance_char_handle);
int BNRG_GattAddService128(const uint8_t uuid[16], uint8_t max_records, uint16_t *handle);
int BNRG_GattAddChar128(uint16_t svc_handle, const uint8_t uuid[16], uint8_t max_len,
                        uint8_t props, uint8_t evt_mask, uint16_t *handle);
int BNRG_GattUpdateChar(uint16_t svc_handle, uint16_t char_handle,
                        uint8_t offset, uint8_t len, const uint8_t *val);
int BNRG_SetScanResponse(uint8_t len, const uint8_t *data);
int BNRG_SetDiscoverable(const char *name, uint16_t adv_int_min, uint16_t adv_int_max);

#endif /* BLUENRG_MS_H */
