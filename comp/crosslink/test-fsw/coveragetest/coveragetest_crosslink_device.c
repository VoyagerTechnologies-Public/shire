#include "crosslink_app_coveragetest_common.h"
#include "crosslink_device.h"

/*
 * Tests for the crosslink radio's frame format and its exchange transaction (comp/crosslink/shared/crosslink_device.c).
 */

static const uint8_t TestPayload[] = {0xDE, 0xAD, 0xBE, 0xEF, 0x01};

/* A response the radio would send: one frame for link 1, with both links up. */
static size_t BuildResponse(uint8_t *buffer, size_t capacity, const uint8_t *payload, uint16_t length)
{
    return CROSSLINK_EncodeFrame(CROSSLINK_DEVICE_EXCHANGE_CMD, 1, 0x03, payload, length, buffer, capacity);
}

void Test_CROSSLINK_EncodeFrame(void)
{
    uint8_t buffer[CROSSLINK_DEVICE_MAX_FRAME];
    uint8_t exact[CROSSLINK_DEVICE_HEADER_LEN + sizeof(TestPayload) + CROSSLINK_DEVICE_TRAILER_LEN];
    size_t  length;

    length = CROSSLINK_EncodeFrame(CROSSLINK_DEVICE_EXCHANGE_CMD, 3, 0x05, TestPayload, sizeof(TestPayload), buffer,
                                   sizeof(buffer));
    UtAssert_UINT32_EQ(length, sizeof(exact));
    UtAssert_UINT32_EQ(buffer[0], CROSSLINK_DEVICE_HDR_0);
    UtAssert_UINT32_EQ(buffer[1], CROSSLINK_DEVICE_HDR_1);
    UtAssert_UINT32_EQ(buffer[2], CROSSLINK_DEVICE_EXCHANGE_CMD);
    UtAssert_UINT32_EQ(buffer[3], 3);
    UtAssert_UINT32_EQ(buffer[4], 0x05);
    UtAssert_UINT32_EQ(buffer[5], 0);
    UtAssert_UINT32_EQ(buffer[6], sizeof(TestPayload));
    UtAssert_MemCmp(&buffer[CROSSLINK_DEVICE_HEADER_LEN], TestPayload, sizeof(TestPayload), "payload copied");
    UtAssert_UINT32_EQ(buffer[length - 2], CROSSLINK_DEVICE_TRAILER_0);
    UtAssert_UINT32_EQ(buffer[length - 1], CROSSLINK_DEVICE_TRAILER_1);

    /* The frame fits a buffer of exactly its size, and an empty frame needs no payload pointer. */
    UtAssert_UINT32_EQ(CROSSLINK_EncodeFrame(1, 0, 0, TestPayload, sizeof(TestPayload), exact, sizeof(exact)),
                       sizeof(exact));
    UtAssert_UINT32_EQ(CROSSLINK_EncodeFrame(1, 0, 0, NULL, 0, buffer, sizeof(buffer)),
                       CROSSLINK_DEVICE_HEADER_LEN + CROSSLINK_DEVICE_TRAILER_LEN);

    /* Refusals: too small a buffer, no buffer, a payload with no pointer, a payload longer than the radio carries. */
    UtAssert_UINT32_EQ(CROSSLINK_EncodeFrame(1, 0, 0, TestPayload, sizeof(TestPayload), exact, sizeof(exact) - 1), 0);
    UtAssert_UINT32_EQ(CROSSLINK_EncodeFrame(1, 0, 0, TestPayload, sizeof(TestPayload), NULL, sizeof(exact)), 0);
    UtAssert_UINT32_EQ(CROSSLINK_EncodeFrame(1, 0, 0, NULL, 4, buffer, sizeof(buffer)), 0);
    UtAssert_UINT32_EQ(CROSSLINK_EncodeFrame(1, 0, 0, TestPayload, CROSSLINK_DEVICE_MAX_PAYLOAD + 1, buffer, sizeof(buffer)), 0);
}

void Test_CROSSLINK_DecodeFrame(void)
{
    uint8_t                  buffer[CROSSLINK_DEVICE_MAX_FRAME];
    crosslink_device_frame_t frame;
    size_t                   length = BuildResponse(buffer, sizeof(buffer), TestPayload, sizeof(TestPayload));

    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), 0);
    UtAssert_UINT32_EQ(frame.cmd, CROSSLINK_DEVICE_EXCHANGE_CMD);
    UtAssert_UINT32_EQ(frame.link, 1);
    UtAssert_UINT32_EQ(frame.up_mask, 0x03);
    UtAssert_UINT32_EQ(frame.length, sizeof(TestPayload));
    UtAssert_MemCmp(frame.payload, TestPayload, sizeof(TestPayload), "payload points into the buffer");

    /* An empty frame decodes too. */
    length = BuildResponse(buffer, sizeof(buffer), NULL, 0);
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), 0);
    UtAssert_UINT32_EQ(frame.length, 0);

    /* Everything that is not exactly one well formed frame is refused. */
    length = BuildResponse(buffer, sizeof(buffer), TestPayload, sizeof(TestPayload));
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(NULL, length, &frame), -1);
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, NULL), -1);
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, CROSSLINK_DEVICE_HEADER_LEN, &frame), -1);
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length - 1, &frame), -1);
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length + 1, &frame), -1);

    buffer[0] ^= 0xFF;
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), -1);
    buffer[0] ^= 0xFF;
    buffer[1] ^= 0xFF;
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), -1);
    buffer[1] ^= 0xFF;

    buffer[length - 2] ^= 0xFF;
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), -1);
    buffer[length - 2] ^= 0xFF;
    buffer[length - 1] ^= 0xFF;
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), -1);
    buffer[length - 1] ^= 0xFF;

    /* A length field larger than the radio carries. */
    buffer[5] = 0xFF;
    buffer[6] = 0xFF;
    UT_TEST_FUNCTION_RC(CROSSLINK_DecodeFrame(buffer, length, &frame), -1);
}

/* Prepares the UART stubs for one successful exchange that transmits tx_length bytes and receives `response`. */
static void SetUpExchange(const uint8_t *response, size_t response_length, size_t tx_length)
{
    UT_SetDefaultReturnValue(UT_KEY(uart_write_port),
                             (int32)(CROSSLINK_DEVICE_HEADER_LEN + tx_length + CROSSLINK_DEVICE_TRAILER_LEN));
    UT_SetDefaultReturnValue(UT_KEY(uart_bytes_available), 4096);
    UT_SetDataBuffer(UT_KEY(uart_read_port), (void *)response, response_length, false);
    UT_SetDeferredRetcode(UT_KEY(uart_read_port), 1, (int32)CROSSLINK_DEVICE_HEADER_LEN);
    UT_SetDeferredRetcode(UT_KEY(uart_read_port), 1, (int32)(response_length - CROSSLINK_DEVICE_HEADER_LEN));
}

void Test_CROSSLINK_Exchange(void)
{
    uart_info_t              device;
    crosslink_device_frame_t rx;
    uint8_t                  rx_payload[CROSSLINK_DEVICE_MAX_PAYLOAD];
    uint8_t                  response[CROSSLINK_DEVICE_MAX_FRAME];
    uint8_t                  tx[] = {1, 2, 3};
    size_t                   length;

    memset(&device, 0, sizeof(device));

    /* A frame goes out and one comes back. */
    length = BuildResponse(response, sizeof(response), TestPayload, sizeof(TestPayload));
    SetUpExchange(response, length, sizeof(tx));
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_SUCCESS);
    UtAssert_UINT32_EQ(rx.link, 1);
    UtAssert_UINT32_EQ(rx.up_mask, 0x03);
    UtAssert_UINT32_EQ(rx.length, sizeof(TestPayload));
    UtAssert_MemCmp(rx.payload, TestPayload, sizeof(TestPayload), "payload copied out of the response");
    UtAssert_True(rx.payload == rx_payload, "the frame points at the caller's buffer");
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(uart_flush)), 1);

    /* Nothing comes back: an empty frame, and the payload buffer is untouched. */
    UT_ResetState(0);
    length = CROSSLINK_EncodeFrame(CROSSLINK_DEVICE_EXCHANGE_CMD, CROSSLINK_DEVICE_NO_LINK, 0x01, NULL, 0, response,
                                   sizeof(response));
    SetUpExchange(response, length, 0);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, CROSSLINK_DEVICE_NO_LINK, NULL, 0, &rx, rx_payload), OS_SUCCESS);
    UtAssert_UINT32_EQ(rx.link, CROSSLINK_DEVICE_NO_LINK);
    UtAssert_UINT32_EQ(rx.length, 0);
    UtAssert_UINT32_EQ(rx.up_mask, 0x01);
}

void Test_CROSSLINK_Exchange_Failures(void)
{
    uart_info_t              device;
    crosslink_device_frame_t rx;
    uint8_t                  rx_payload[CROSSLINK_DEVICE_MAX_PAYLOAD];
    uint8_t                  response[CROSSLINK_DEVICE_MAX_FRAME];
    uint8_t                  tx[] = {1, 2, 3};
    size_t                   length;

    memset(&device, 0, sizeof(device));
    length = BuildResponse(response, sizeof(response), TestPayload, sizeof(TestPayload));

    /* Bad arguments. */
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(NULL, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), NULL, rx_payload), OS_ERROR);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, NULL), OS_ERROR);

    /* A frame the radio cannot carry never reaches the UART. */
    UT_ResetState(0);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, CROSSLINK_DEVICE_MAX_PAYLOAD + 1, &rx, rx_payload), OS_ERROR);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(uart_write_port)), 0);

    /* The UART cannot be flushed, or the write is short. */
    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(uart_flush), UART_ERROR);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(uart_write_port), 1);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    /* No response arrives within the timeout, for the header and then for the payload. */
    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(uart_write_port), (int32)(CROSSLINK_DEVICE_HEADER_LEN + 3 + CROSSLINK_DEVICE_TRAILER_LEN));
    UT_SetDefaultReturnValue(UT_KEY(uart_bytes_available), 0);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    UT_ResetState(0);
    SetUpExchange(response, length, sizeof(tx));
    UT_SetDefaultReturnValue(UT_KEY(uart_bytes_available), 0);
    UT_SetDeferredRetcode(UT_KEY(uart_bytes_available), 1, 4096); /* the header is there, the rest never comes */
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    /* The header read is short, or the payload read is short. */
    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(uart_write_port), (int32)(CROSSLINK_DEVICE_HEADER_LEN + 3 + CROSSLINK_DEVICE_TRAILER_LEN));
    UT_SetDefaultReturnValue(UT_KEY(uart_bytes_available), 4096);
    UT_SetDataBuffer(UT_KEY(uart_read_port), response, length, false);
    UT_SetDeferredRetcode(UT_KEY(uart_read_port), 1, 3);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(uart_write_port), (int32)(CROSSLINK_DEVICE_HEADER_LEN + 3 + CROSSLINK_DEVICE_TRAILER_LEN));
    UT_SetDefaultReturnValue(UT_KEY(uart_bytes_available), 4096);
    UT_SetDataBuffer(UT_KEY(uart_read_port), response, length, false);
    UT_SetDeferredRetcode(UT_KEY(uart_read_port), 1, (int32)CROSSLINK_DEVICE_HEADER_LEN);
    UT_SetDeferredRetcode(UT_KEY(uart_read_port), 1, 2);
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    /* A response that claims more payload than the radio carries. */
    UT_ResetState(0);
    response[5] = 0xFF;
    response[6] = 0xFF;
    SetUpExchange(response, length, sizeof(tx));
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    /* A response that is not a well formed exchange frame. */
    UT_ResetState(0);
    length = BuildResponse(response, sizeof(response), TestPayload, sizeof(TestPayload));
    response[length - 1] ^= 0xFF;
    SetUpExchange(response, length, sizeof(tx));
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);

    UT_ResetState(0);
    length = CROSSLINK_EncodeFrame(0x77, 1, 0, NULL, 0, response, sizeof(response));
    SetUpExchange(response, length, sizeof(tx));
    UT_TEST_FUNCTION_RC(CROSSLINK_Exchange(&device, 0, tx, sizeof(tx), &rx, rx_payload), OS_ERROR);
}

/*
 * Setup function prior to every test
 */
void Crosslink_UT_Setup(void)
{
    UT_ResetState(0);
}

/*
 * Teardown function after every test
 */
void Crosslink_UT_TearDown(void) {}

/*
 * Register the test cases to execute with the unit test tool
 */
void UtTest_Setup(void)
{
    ADD_TEST(CROSSLINK_EncodeFrame);
    ADD_TEST(CROSSLINK_DecodeFrame);
    ADD_TEST(CROSSLINK_Exchange);
    ADD_TEST(CROSSLINK_Exchange_Failures);
}
