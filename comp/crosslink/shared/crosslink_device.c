#include "crosslink_device.h"

#include <string.h>

size_t CROSSLINK_EncodeFrame(uint8_t cmd, uint8_t link, uint8_t up_mask, const uint8_t *payload, uint16_t length,
                             uint8_t *out, size_t capacity)
{
    size_t total = CROSSLINK_DEVICE_HEADER_LEN + (size_t)length + CROSSLINK_DEVICE_TRAILER_LEN;

    if (!out || length > CROSSLINK_DEVICE_MAX_PAYLOAD || (length > 0U && !payload) || total > capacity)
    {
        return 0;
    }

    out[0] = CROSSLINK_DEVICE_HDR_0;
    out[1] = CROSSLINK_DEVICE_HDR_1;
    out[2] = cmd;
    out[3] = link;
    out[4] = up_mask;
    out[5] = (uint8_t)(length >> 8);
    out[6] = (uint8_t)(length & 0xFFU);
    if (length > 0U)
    {
        memcpy(&out[CROSSLINK_DEVICE_HEADER_LEN], payload, length);
    }
    out[CROSSLINK_DEVICE_HEADER_LEN + length] = CROSSLINK_DEVICE_TRAILER_0;
    out[CROSSLINK_DEVICE_HEADER_LEN + length + 1U] = CROSSLINK_DEVICE_TRAILER_1;
    return total;
}

int32_t CROSSLINK_DecodeFrame(const uint8_t *buffer, size_t length, crosslink_device_frame_t *frame)
{
    uint16_t payload_length;

    if (!buffer || !frame || length < CROSSLINK_DEVICE_HEADER_LEN + CROSSLINK_DEVICE_TRAILER_LEN)
    {
        return -1;
    }
    if (buffer[0] != CROSSLINK_DEVICE_HDR_0 || buffer[1] != CROSSLINK_DEVICE_HDR_1)
    {
        return -1;
    }

    payload_length = (uint16_t)(((uint16_t)buffer[5] << 8) | buffer[6]);
    if (payload_length > CROSSLINK_DEVICE_MAX_PAYLOAD ||
        length != CROSSLINK_DEVICE_HEADER_LEN + (size_t)payload_length + CROSSLINK_DEVICE_TRAILER_LEN)
    {
        return -1;
    }
    if (buffer[CROSSLINK_DEVICE_HEADER_LEN + payload_length] != CROSSLINK_DEVICE_TRAILER_0 ||
        buffer[CROSSLINK_DEVICE_HEADER_LEN + payload_length + 1U] != CROSSLINK_DEVICE_TRAILER_1)
    {
        return -1;
    }

    frame->cmd = buffer[2];
    frame->link = buffer[3];
    frame->up_mask = buffer[4];
    frame->length = payload_length;
    frame->payload = &buffer[CROSSLINK_DEVICE_HEADER_LEN];
    return 0;
}

#ifndef CFE_TABLE_BUILD
/* Waits until at least `wanted` response bytes are available, polling in milliseconds like the other devices. */
static int32_t CROSSLINK_WaitFor(uart_info_t *device, int32_t wanted)
{
    uint32_t waited_ms = 0;

    while (uart_bytes_available(device) < wanted)
    {
        if (waited_ms >= CROSSLINK_CFG_MS_TIMEOUT)
        {
            return OS_ERROR;
        }
        waited_ms++;
        OS_TaskDelay(1);
    }
    return OS_SUCCESS;
}

int32_t CROSSLINK_Exchange(uart_info_t *device, uint8_t link, const uint8_t *tx_payload, uint16_t tx_length,
                           crosslink_device_frame_t *rx, uint8_t *rx_payload)
{
    uint8_t  request[CROSSLINK_DEVICE_MAX_FRAME];
    uint8_t  response[CROSSLINK_DEVICE_MAX_FRAME];
    size_t   request_length;
    size_t   response_length;
    int32_t  bytes;

    if (!device || !rx || !rx_payload)
    {
        return OS_ERROR;
    }

    request_length = CROSSLINK_EncodeFrame(CROSSLINK_DEVICE_EXCHANGE_CMD, link, 0U, tx_payload, tx_length, request,
                                           sizeof(request));
    if (request_length == 0U)
    {
        return OS_ERROR;
    }

    /* Anything left from an earlier failed exchange would be mistaken for this response. */
    if (uart_flush(device) != UART_SUCCESS)
    {
        return OS_ERROR;
    }
    bytes = uart_write_port(device, request, (uint32_t)request_length);
    if (bytes != (int32_t)request_length)
    {
        return OS_ERROR;
    }

    /* The simulator sends the response before it completes the request, so it is normally already here. */
    if (CROSSLINK_WaitFor(device, (int32_t)(CROSSLINK_DEVICE_HEADER_LEN + CROSSLINK_DEVICE_TRAILER_LEN)) != OS_SUCCESS)
    {
        return OS_ERROR;
    }
    bytes = uart_read_port(device, response, CROSSLINK_DEVICE_HEADER_LEN);
    if (bytes != (int32_t)CROSSLINK_DEVICE_HEADER_LEN)
    {
        return OS_ERROR;
    }
    response_length = CROSSLINK_DEVICE_HEADER_LEN +
                      (size_t)(((uint16_t)response[5] << 8) | response[6]) + CROSSLINK_DEVICE_TRAILER_LEN;
    if (response_length > sizeof(response))
    {
        return OS_ERROR;
    }
    if (CROSSLINK_WaitFor(device, (int32_t)(response_length - CROSSLINK_DEVICE_HEADER_LEN)) != OS_SUCCESS)
    {
        return OS_ERROR;
    }
    bytes = uart_read_port(device, &response[CROSSLINK_DEVICE_HEADER_LEN],
                           (uint32_t)(response_length - CROSSLINK_DEVICE_HEADER_LEN));
    if (bytes != (int32_t)(response_length - CROSSLINK_DEVICE_HEADER_LEN))
    {
        return OS_ERROR;
    }

    if (CROSSLINK_DecodeFrame(response, response_length, rx) != 0 || rx->cmd != CROSSLINK_DEVICE_EXCHANGE_CMD)
    {
        return OS_ERROR;
    }
    if (rx->length > 0U)
    {
        memcpy(rx_payload, rx->payload, rx->length);
        rx->payload = rx_payload;
    }
    return OS_SUCCESS;
}
#endif
