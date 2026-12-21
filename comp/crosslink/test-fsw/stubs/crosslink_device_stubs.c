#include "utgenstub.h"
#include "crosslink_device.h"

#include <string.h>

/*
 * ----------------------------------------------------
 * Default behavior of CROSSLINK_Exchange(): the radio has nothing for the flight software and reports both links up.
 * A test that needs frames installs its own handler.
 * ----------------------------------------------------
 */
void UT_DefaultHandler_CROSSLINK_Exchange(void *UserObj, UT_EntryKey_t FuncKey, const UT_StubContext_t *Context)
{
    crosslink_device_frame_t *rx = UT_Hook_GetArgValueByName(Context, "rx", crosslink_device_frame_t *);

    if (rx != NULL)
    {
        memset(rx, 0, sizeof(*rx));
        rx->cmd     = CROSSLINK_DEVICE_EXCHANGE_CMD;
        rx->link    = CROSSLINK_DEVICE_NO_LINK;
        rx->up_mask = 0x03;
    }
}

/*
 * ----------------------------------------------------
 * Generated stub function for CROSSLINK_Exchange()
 * ----------------------------------------------------
 */
int32_t CROSSLINK_Exchange(uart_info_t *device, uint8_t link, const uint8_t *tx_payload, uint16_t tx_length,
                           crosslink_device_frame_t *rx, uint8_t *rx_payload)
{
    UT_GenStub_SetupReturnBuffer(CROSSLINK_Exchange, int32_t);

    UT_GenStub_AddParam(CROSSLINK_Exchange, uart_info_t *, device);
    UT_GenStub_AddParam(CROSSLINK_Exchange, uint8_t, link);
    UT_GenStub_AddParam(CROSSLINK_Exchange, const uint8_t *, tx_payload);
    UT_GenStub_AddParam(CROSSLINK_Exchange, uint16_t, tx_length);
    UT_GenStub_AddParam(CROSSLINK_Exchange, crosslink_device_frame_t *, rx);
    UT_GenStub_AddParam(CROSSLINK_Exchange, uint8_t *, rx_payload);

    UT_GenStub_Execute(CROSSLINK_Exchange, Basic, UT_DefaultHandler_CROSSLINK_Exchange);

    return UT_GenStub_GetReturnValue(CROSSLINK_Exchange, int32_t);
}
