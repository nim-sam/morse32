#include "Bluetooth/bluenrg_ms.h"
#include "main.h"
#include <string.h>

// SPI protocol:
//   write: send {0x0A,0,0,0,0}. Reply[0] == 0x02 means ready and reply[1] is
//          the free buffer size. Then send the packet.
//   read:  send {0x0B,0,0,0,0}. Reply[3..4] is the number of bytes waiting.
// The module holds BLE_IRQ high while it has data for us.

extern SPI_HandleTypeDef hspi3;

#define SPI_TIMEOUT_MS        10
#define WRITE_READY_TIMEOUT   100
#define COMMAND_TIMEOUT_MS    1000
#define INIT_TIMEOUT_MS       1000

#define HCI_COMMAND_PACKET    0x01
#define HCI_EVENT_PACKET      0x04
#define EVT_COMMAND_COMPLETE  0x0E
#define EVT_COMMAND_STATUS    0x0F

#define OP_WRITE_CONFIG_DATA     0xFC0C
#define OP_SET_TX_POWER          0xFC0F
#define OP_GAP_SET_DISCOVERABLE  0xFC83
#define OP_GAP_INIT              0xFC8A
#define OP_GATT_INIT             0xFD01
#define OP_GATT_ADD_SERVICE      0xFD02
#define OP_GATT_ADD_CHAR         0xFD04
#define OP_GATT_UPDATE_CHAR      0xFD06
#define OP_SET_SCAN_RESPONSE     0x2009

static bluenrg_event_callback_t event_callback;
static volatile uint8_t module_ready;

static uint8_t tx_buffer[BLUENRG_MAX_PACKET];
static uint8_t rx_buffer[BLUENRG_MAX_PACKET];
static uint8_t ff_buffer[BLUENRG_MAX_PACKET];
static uint8_t dummy_buffer[BLUENRG_MAX_PACKET];

// The command waiting for a reply
static uint16_t pending_opcode;
static volatile uint8_t pending_done;
static int pending_status;
static uint8_t *pending_reply;
static uint8_t pending_reply_len;

static void cs_low(void)
{
    HAL_GPIO_WritePin(BLE_CS_GPIO_Port, BLE_CS_Pin, GPIO_PIN_RESET);
}

static void cs_high(void)
{
    HAL_GPIO_WritePin(BLE_CS_GPIO_Port, BLE_CS_Pin, GPIO_PIN_SET);
}

static uint8_t irq_is_high(void)
{
    return HAL_GPIO_ReadPin(BLE_IRQ_GPIO_Port, BLE_IRQ_Pin) == GPIO_PIN_SET;
}

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = value & 0xFF;
    p[1] = value >> 8;
}

static uint16_t get16(const uint8_t *p)
{
    return p[0] | (p[1] << 8);
}

static int spi_write(const uint8_t *data, uint16_t len)
{
    uint8_t header_out[5] = { 0x0A, 0, 0, 0, 0 };
    uint8_t header_in[5];
    uint32_t start_ms = HAL_GetTick();

    for (;;) {
        cs_low();
        HAL_SPI_TransmitReceive(&hspi3, header_out, header_in, 5, SPI_TIMEOUT_MS);
        if (header_in[0] == 0x02 && header_in[1] >= len) {
            HAL_SPI_TransmitReceive(&hspi3, (uint8_t *)data, dummy_buffer, len, SPI_TIMEOUT_MS);
            cs_high();
            return 0;
        }
        cs_high();
        if (HAL_GetTick() - start_ms > WRITE_READY_TIMEOUT) {
            return BLUENRG_ERR_TRANSPORT;
        }
        for (volatile int i = 0; i < 200; i++) {
        }
    }
}

static uint16_t spi_read(uint8_t *data, uint16_t max_len)
{
    uint8_t header_out[5] = { 0x0B, 0, 0, 0, 0 };
    uint8_t header_in[5];
    uint16_t len = 0;

    cs_low();
    HAL_SPI_TransmitReceive(&hspi3, header_out, header_in, 5, SPI_TIMEOUT_MS);
    if (header_in[0] == 0x02) {
        len = get16(&header_in[3]);
        if (len > max_len) {
            len = max_len;
        }
        if (len > 0) {
            HAL_SPI_TransmitReceive(&hspi3, ff_buffer, data, len, SPI_TIMEOUT_MS);
        }
    }
    cs_high();
    return len;
}

static void handle_event(const uint8_t *evt, uint16_t len)
{
    uint8_t code;
    uint8_t params_len;
    const uint8_t *params;

    if (len < 2) {
        return;
    }
    code = evt[0];
    params_len = evt[1];
    params = evt + 2;
    if (params_len > len - 2) {
        params_len = len - 2;
    }

    // Reply to the pending command
    if (code == EVT_COMMAND_COMPLETE && params_len >= 4 && pending_opcode != 0 &&
        get16(&params[1]) == pending_opcode) {
        pending_status = params[3];
        if (pending_reply != NULL) {
            uint8_t n = params_len - 4;
            if (n > pending_reply_len) {
                n = pending_reply_len;
            }
            memcpy(pending_reply, &params[4], n);
        }
        pending_done = 1;
        return;
    }
    if (code == EVT_COMMAND_STATUS && params_len >= 4 && pending_opcode != 0 &&
        get16(&params[2]) == pending_opcode) {
        pending_status = params[0];
        pending_done = 1;
        return;
    }

    if (code == EVT_VENDOR && params_len >= 2 && get16(params) == VEVT_HAL_INITIALIZED) {
        module_ready = 1;
    }
    if (event_callback != NULL) {
        event_callback(evt);
    }
}

void bluenrg_poll(void)
{
    while (irq_is_high()) {
        uint16_t len = spi_read(rx_buffer, sizeof(rx_buffer));
        if (len == 0) {
            break;
        }
        if (rx_buffer[0] == HCI_EVENT_PACKET && len >= 3) {
            handle_event(&rx_buffer[1], len - 1);
        }
    }
}

int bluenrg_init(bluenrg_event_callback_t callback)
{
    uint32_t start_ms;

    memset(ff_buffer, 0xFF, sizeof(ff_buffer));
    event_callback = callback;
    module_ready = 0;
    pending_opcode = 0;

    cs_high();
    HAL_GPIO_WritePin(BLE_RST_GPIO_Port, BLE_RST_Pin, GPIO_PIN_RESET);
    HAL_Delay(5);
    HAL_GPIO_WritePin(BLE_RST_GPIO_Port, BLE_RST_Pin, GPIO_PIN_SET);

    // The module sends a "HAL initialized" event when it has started
    start_ms = HAL_GetTick();
    while (!module_ready) {
        bluenrg_poll();
        if (HAL_GetTick() - start_ms > INIT_TIMEOUT_MS) {
            return BLUENRG_ERR_TIMEOUT;
        }
    }
    return 0;
}

int bluenrg_command(uint16_t opcode, const uint8_t *params, uint8_t params_len,
                    uint8_t *reply, uint8_t reply_len)
{
    uint32_t start_ms;

    if (params_len + 4 > BLUENRG_MAX_PACKET) {
        return BLUENRG_ERR_PARAM;
    }

    tx_buffer[0] = HCI_COMMAND_PACKET;
    put16(&tx_buffer[1], opcode);
    tx_buffer[3] = params_len;
    if (params_len > 0) {
        memcpy(&tx_buffer[4], params, params_len);
    }

    pending_opcode = opcode;
    pending_done = 0;
    pending_status = BLUENRG_ERR_TIMEOUT;
    pending_reply = reply;
    pending_reply_len = reply_len;

    if (spi_write(tx_buffer, params_len + 4) != 0) {
        pending_opcode = 0;
        return BLUENRG_ERR_TRANSPORT;
    }

    start_ms = HAL_GetTick();
    while (!pending_done) {
        bluenrg_poll();
        if (HAL_GetTick() - start_ms > COMMAND_TIMEOUT_MS) {
            break;
        }
    }
    pending_opcode = 0;
    pending_reply = NULL;
    if (!pending_done) {
        return BLUENRG_ERR_TIMEOUT;
    }
    return pending_status;
}

int bluenrg_write_config(uint8_t offset, uint8_t len, const uint8_t *value)
{
    uint8_t params[2 + 32];

    if (len > 32) {
        return BLUENRG_ERR_PARAM;
    }
    params[0] = offset;
    params[1] = len;
    memcpy(&params[2], value, len);
    return bluenrg_command(OP_WRITE_CONFIG_DATA, params, 2 + len, NULL, 0);
}

int bluenrg_set_tx_power(uint8_t high_power, uint8_t pa_level)
{
    uint8_t params[2] = { high_power, pa_level };
    return bluenrg_command(OP_SET_TX_POWER, params, 2, NULL, 0);
}

int bluenrg_gatt_init(void)
{
    return bluenrg_command(OP_GATT_INIT, NULL, 0, NULL, 0);
}

int bluenrg_gap_init(uint8_t name_len, uint16_t *service_handle,
                     uint16_t *name_char_handle, uint16_t *appearance_char_handle)
{
    uint8_t params[3] = { 0x01, 0x00, name_len };  // peripheral, no privacy
    uint8_t reply[6] = { 0 };
    int status = bluenrg_command(OP_GAP_INIT, params, 3, reply, 6);

    *service_handle = get16(&reply[0]);
    *name_char_handle = get16(&reply[2]);
    *appearance_char_handle = get16(&reply[4]);
    return status;
}

int bluenrg_add_service(const uint8_t uuid[16], uint8_t max_records, uint16_t *handle)
{
    uint8_t params[19];
    uint8_t reply[2] = { 0 };
    int status;

    params[0] = 0x02;  // 128-bit UUID
    memcpy(&params[1], uuid, 16);
    params[17] = 0x01;  // primary service
    params[18] = max_records;
    status = bluenrg_command(OP_GATT_ADD_SERVICE, params, 19, reply, 2);
    *handle = get16(reply);
    return status;
}

int bluenrg_add_char(uint16_t service_handle, const uint8_t uuid[16], uint8_t max_len,
                     uint8_t properties, uint8_t event_mask, uint16_t *handle)
{
    uint8_t params[25];
    uint8_t reply[2] = { 0 };
    int status;

    put16(&params[0], service_handle);
    params[2] = 0x02;  // 128-bit UUID
    memcpy(&params[3], uuid, 16);
    params[19] = max_len;
    params[20] = properties;
    params[21] = 0x00;  // no security
    params[22] = event_mask;
    params[23] = 16;    // encryption key size
    params[24] = 1;     // variable length
    status = bluenrg_command(OP_GATT_ADD_CHAR, params, 25, reply, 2);
    *handle = get16(reply);
    return status;
}

int bluenrg_update_char(uint16_t service_handle, uint16_t char_handle,
                        uint8_t offset, uint8_t len, const uint8_t *value)
{
    uint8_t params[6 + 20];

    if (len > 20) {
        return BLUENRG_ERR_PARAM;
    }
    put16(&params[0], service_handle);
    put16(&params[2], char_handle);
    params[4] = offset;
    params[5] = len;
    memcpy(&params[6], value, len);
    return bluenrg_command(OP_GATT_UPDATE_CHAR, params, 6 + len, NULL, 0);
}

int bluenrg_set_scan_response(uint8_t len, const uint8_t *data)
{
    uint8_t params[32] = { 0 };

    if (len > 31) {
        return BLUENRG_ERR_PARAM;
    }
    params[0] = len;
    memcpy(&params[1], data, len);
    return bluenrg_command(OP_SET_SCAN_RESPONSE, params, 32, NULL, 0);
}

int bluenrg_set_discoverable(const char *name, uint16_t interval_min, uint16_t interval_max)
{
    uint8_t params[40];
    uint8_t i = 0;
    uint8_t name_len = strlen(name);

    if (name_len > 20) {
        return BLUENRG_ERR_PARAM;
    }
    params[i++] = 0x00;  // connectable, undirected advertising
    put16(&params[i], interval_min);
    i += 2;
    put16(&params[i], interval_max);
    i += 2;
    params[i++] = 0x00;  // public address
    params[i++] = 0x00;  // no whitelist
    params[i++] = name_len + 1;
    params[i++] = 0x09;  // complete local name
    memcpy(&params[i], name, name_len);
    i += name_len;
    params[i++] = 0;     // no service UUID list
    put16(&params[i], 0);  // no preferred connection interval
    i += 2;
    put16(&params[i], 0);
    i += 2;
    return bluenrg_command(OP_GAP_SET_DISCOVERABLE, params, i, NULL, 0);
}
