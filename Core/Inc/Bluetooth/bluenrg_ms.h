#ifndef BLUENRG_MS_H
#define BLUENRG_MS_H

#include <stdint.h>

// Minimal driver for the on-board BlueNRG-MS module (SPI3).
// Not thread-safe: only call it from one task.

#define BLUENRG_MAX_PACKET  128

#define BLUENRG_SUCCESS          0x00
#define BLUENRG_ERR_TRANSPORT    (-1)  // module never became ready on SPI
#define BLUENRG_ERR_TIMEOUT      (-2)  // no reply to a command
#define BLUENRG_ERR_PARAM        (-3)

// GATT characteristic properties
#define CHAR_PROP_READ           0x02
#define CHAR_PROP_WRITE_NO_RESP  0x04
#define CHAR_PROP_WRITE          0x08
#define CHAR_PROP_NOTIFY         0x10

#define GATT_NOTIFY_ATTR_WRITE   0x01

// Event codes
#define EVT_DISCONN_COMPLETE     0x05
#define EVT_LE_META              0x3E
#define EVT_LE_CONN_COMPLETE     0x01
#define EVT_VENDOR               0xFF
#define VEVT_HAL_INITIALIZED     0x0001
#define VEVT_GATT_ATTR_MODIFIED  0x0C01

// evt[0] = event code, evt[1] = parameter length, evt + 2 = parameters
typedef void (*bluenrg_event_callback_t)(const uint8_t *evt);

int bluenrg_init(bluenrg_event_callback_t callback);
void bluenrg_poll(void);
int bluenrg_command(uint16_t opcode, const uint8_t *params, uint8_t params_len,
                    uint8_t *reply, uint8_t reply_len);

int bluenrg_write_config(uint8_t offset, uint8_t len, const uint8_t *value);
int bluenrg_set_tx_power(uint8_t high_power, uint8_t pa_level);
int bluenrg_gatt_init(void);
int bluenrg_gap_init(uint8_t name_len, uint16_t *service_handle,
                     uint16_t *name_char_handle, uint16_t *appearance_char_handle);
int bluenrg_add_service(const uint8_t uuid[16], uint8_t max_records, uint16_t *handle);
int bluenrg_add_char(uint16_t service_handle, const uint8_t uuid[16], uint8_t max_len,
                     uint8_t properties, uint8_t event_mask, uint16_t *handle);
int bluenrg_update_char(uint16_t service_handle, uint16_t char_handle,
                        uint8_t offset, uint8_t len, const uint8_t *value);
int bluenrg_set_scan_response(uint8_t len, const uint8_t *data);
int bluenrg_set_discoverable(const char *name, uint16_t interval_min, uint16_t interval_max);

#endif
