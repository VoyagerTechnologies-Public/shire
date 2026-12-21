#include "crosslink_app_coveragetest_common.h"
#include "ut_crosslink_app.h"

/*
 * Coverage tests for the crosslink flight application (comp/crosslink/src/crosslink_app.c), built with the fixed
 * two link configuration in crosslink_test_cfg.h.
 */

typedef struct
{
    uint16 ExpectedEvent;
    uint32 MatchCount;
} UT_CheckEvent_t;

/* Counts the events with a given ID. */
static int32 UT_CheckEvent_Hook(void *UserObj, int32 StubRetcode, uint32 CallCount, const UT_StubContext_t *Context,
                                va_list va)
{
    UT_CheckEvent_t *State = UserObj;

    if (Context->ArgCount > 0 && UT_Hook_GetArgValueByName(Context, "EventID", uint16) == State->ExpectedEvent)
    {
        ++State->MatchCount;
    }
    return 0;
}

static void UT_CheckEvent_Setup(UT_CheckEvent_t *Evt, uint16 ExpectedEvent)
{
    memset(Evt, 0, sizeof(*Evt));
    Evt->ExpectedEvent = ExpectedEvent;
    UT_SetVaHookFunction(UT_KEY(CFE_EVS_SendEvent), UT_CheckEvent_Hook, Evt);
}

/* Presents one command or request to the application, as the pipe would. */
static void UT_Deliver(uint16 MsgIdValue, CFE_MSG_FcnCode_t FcnCode, size_t Size)
{
    /* The application reads the message id and function code once to dispatch and again in its handler or to report
     * a bad length, so the test provides each twice. */
    CFE_SB_MsgId_t    MsgIds[2]   = {CFE_SB_ValueToMsgId(MsgIdValue), CFE_SB_ValueToMsgId(MsgIdValue)};
    CFE_MSG_FcnCode_t FcnCodes[2] = {FcnCode, FcnCode};

    /* Whatever an earlier delivery did not read must not be read first. */
    UT_ResetState(UT_KEY(CFE_MSG_GetMsgId));
    UT_ResetState(UT_KEY(CFE_MSG_GetFcnCode));
    UT_ResetState(UT_KEY(CFE_MSG_GetSize));

    UT_SetDataBuffer(UT_KEY(CFE_MSG_GetMsgId), MsgIds, sizeof(MsgIds), true);
    UT_SetDataBuffer(UT_KEY(CFE_MSG_GetFcnCode), FcnCodes, sizeof(FcnCodes), true);
    UT_SetDataBuffer(UT_KEY(CFE_MSG_GetSize), &Size, sizeof(Size), true);
}

/*
 * The radio and BPNode, scripted. Each OS_SocketRecvFrom call returns the next number of bytes in RecvScript, and
 * each exchange that asks for what has arrived returns the next frame in FrameScript.
 */
#define SCRIPT_LENGTH 16
static int32  RecvScript[SCRIPT_LENGTH];
static uint32 RecvCalls;
static struct
{
    uint8  Link;
    uint16 Length;
} FrameScript[SCRIPT_LENGTH];
static uint32 FrameCalls;
static uint8  LinksUpReported;
static uint8  LastTxLink;
static uint16 LastTxLength;
static uint32 TxExchanges;

static void ResetScripts(void)
{
    memset(RecvScript, 0, sizeof(RecvScript));
    memset(FrameScript, 0, sizeof(FrameScript));
    RecvCalls       = 0;
    FrameCalls      = 0;
    TxExchanges     = 0;
    LinksUpReported = 0x03;
    for (uint32 i = 0; i < SCRIPT_LENGTH; i++)
    {
        FrameScript[i].Link = CROSSLINK_DEVICE_NO_LINK;
    }
}

static void RecvHandler(void *UserObj, UT_EntryKey_t FuncKey, const UT_StubContext_t *Context)
{
    int32 Bytes = (RecvCalls < SCRIPT_LENGTH) ? RecvScript[RecvCalls] : 0;

    RecvCalls++;
    if (Bytes > 0)
    {
        memset(UT_Hook_GetArgValueByName(Context, "buffer", void *), 0x5A, (size_t)Bytes);
    }
    UT_Stub_CopyToReturnValue(FuncKey, &Bytes, sizeof(Bytes));
}

static void ExchangeHandler(void *UserObj, UT_EntryKey_t FuncKey, const UT_StubContext_t *Context)
{
    crosslink_device_frame_t *rx = UT_Hook_GetArgValueByName(Context, "rx", crosslink_device_frame_t *);
    uint8                     link = UT_Hook_GetArgValueByName(Context, "link", uint8);
    uint16                    tx_length = UT_Hook_GetArgValueByName(Context, "tx_length", uint16);

    memset(rx, 0, sizeof(*rx));
    rx->cmd     = CROSSLINK_DEVICE_EXCHANGE_CMD;
    rx->link    = CROSSLINK_DEVICE_NO_LINK;
    rx->up_mask = LinksUpReported;
    if (tx_length > 0)
    {
        LastTxLink   = link;
        LastTxLength = tx_length;
        TxExchanges++;
    }
    else if (FrameCalls < SCRIPT_LENGTH)
    {
        rx->link   = FrameScript[FrameCalls].Link;
        rx->length = FrameScript[FrameCalls].Length;
        FrameCalls++;
    }
}

static void UseScripts(void)
{
    UT_SetHandlerFunction(UT_KEY(OS_SocketRecvFrom), RecvHandler, NULL);
    UT_SetHandlerFunction(UT_KEY(CROSSLINK_Exchange), ExchangeHandler, NULL);
}

static void EnableForTest(void)
{
    UT_ResetState(0);
    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled = CROSSLINK_DEVICE_ENABLED;
    CROSSLINK_AppData.HkTelemetryPkt.NumLinks      = CROSSLINK_CFG_NUM_LINKS;
    CROSSLINK_AppData.ContactsUp                   = 0x03;
    ResetScripts();
    UseScripts();
}

/*
**********************************************************************************
**          TEST CASE FUNCTIONS
**********************************************************************************
*/

void Test_CROSSLINK_AppMain(void)
{
    UT_CheckEvent_t EventTest;

    /* Nominal: initialization succeeds, no messages arrive, the loop ends, and the radio is closed on the way out. */
    CROSSLINK_AppMain();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_ES_ExitApp)), 1);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(uart_close_port)), 1);

    /* Initialization fails. */
    UT_ResetState(0);
    UT_SetDeferredRetcode(UT_KEY(CFE_EVS_Register), 1, CFE_EVS_INVALID_PARAMETER);
    CROSSLINK_AppMain();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.RunStatus, CFE_ES_RunStatus_APP_ERROR);

    /* One pass of the loop handles a message. */
    UT_ResetState(0);
    UT_SetDeferredRetcode(UT_KEY(CFE_ES_RunLoop), 1, true);
    UT_Deliver(CROSSLINK_PUMP_MID, 0, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_AppMain();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_ReceiveBuffer)), 1);

    /* A read error ends the loop with an event. */
    UT_ResetState(0);
    UT_SetDeferredRetcode(UT_KEY(CFE_ES_RunLoop), 1, true);
    UT_SetDeferredRetcode(UT_KEY(CFE_SB_ReceiveBuffer), 1, CFE_SB_PIPE_RD_ERR);
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_PIPE_ERR_EID);
    CROSSLINK_AppMain();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
}

void Test_CROSSLINK_AppInit(void)
{
    UT_CheckEvent_t EventTest;

    UT_TEST_FUNCTION_RC(CROSSLINK_AppInit(), CFE_SUCCESS);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.NumLinks, CROSSLINK_CFG_NUM_LINKS);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_ENABLED);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.ContactsUp, 0x03);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_Subscribe)), 3);

    /* Each step that can fail, in order. */
    UT_SetDeferredRetcode(UT_KEY(CFE_EVS_Register), 1, CFE_EVS_INVALID_PARAMETER);
    UT_TEST_FUNCTION_RC(CROSSLINK_AppInit(), CFE_EVS_INVALID_PARAMETER);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_ES_WriteToSysLog)), 1);

    UT_SetDeferredRetcode(UT_KEY(CFE_SB_CreatePipe), 1, CFE_SB_BAD_ARGUMENT);
    UT_TEST_FUNCTION_RC(CROSSLINK_AppInit(), CFE_SB_BAD_ARGUMENT);

    for (uint32 subscription = 1; subscription <= 3; subscription++)
    {
        UT_ResetState(0);
        for (uint32 earlier = 1; earlier < subscription; earlier++)
        {
            UT_SetDeferredRetcode(UT_KEY(CFE_SB_Subscribe), 1, CFE_SUCCESS);
        }
        UT_SetDeferredRetcode(UT_KEY(CFE_SB_Subscribe), 1, CFE_SB_BAD_ARGUMENT);
        UT_TEST_FUNCTION_RC(CROSSLINK_AppInit(), CFE_SB_BAD_ARGUMENT);
    }

    /* The radio cannot be opened: initialization still succeeds, with the device left disabled. */
    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(uart_init_port), OS_ERROR);
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_UART_INIT_ERR_EID);
    UT_TEST_FUNCTION_RC(CROSSLINK_AppInit(), CFE_SUCCESS);
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_DISABLED);

    /* Not being able to announce startup is logged but does not fail initialization. */
    UT_ResetState(0);
    UT_SetDefaultReturnValue(UT_KEY(CFE_EVS_SendEvent), CFE_EVS_INVALID_PARAMETER);
    UT_TEST_FUNCTION_RC(CROSSLINK_AppInit(), CFE_EVS_INVALID_PARAMETER);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_ES_WriteToSysLog)), 1);
}

void Test_CROSSLINK_ProcessCommandPacket(void)
{
    UT_CheckEvent_t EventTest;

    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));

    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_NOOP_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessCommandPacket();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandCount, 1);

    UT_Deliver(CROSSLINK_REQ_HK_MID, CROSSLINK_REQ_HK_TLM, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessCommandPacket();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 1);

    /* The scheduler's message runs one exchange pass; the device is disabled here, so nothing moves. */
    UT_Deliver(CROSSLINK_PUMP_MID, 0, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessCommandPacket();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CROSSLINK_Exchange)), 0);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_PROCESS_CMD_ERR_EID);
    UT_Deliver(0x0123, 0, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessCommandPacket();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount, 1);
}

void Test_CROSSLINK_ProcessGroundCommand(void)
{
    UT_CheckEvent_t EventTest;

    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    CROSSLINK_AppData.HkTelemetryPkt.NumLinks = CROSSLINK_CFG_NUM_LINKS;

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_CMD_NOOP_INF_EID);
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_NOOP_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);

    /* Enable starts the device, a second enable is refused, disable stops it, and a second disable is refused. */
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_ENABLE_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_ENABLED);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_ENABLE_ERR_EID);
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_ENABLE_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);

    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_DISABLE_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_DISABLED);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_DISABLE_ERR_EID);
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_DISABLE_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);

    /* Reset clears the counters. */
    CROSSLINK_AppData.HkTelemetryPkt.FramesSent = 9;
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_RESET_COUNTERS_CC, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesSent, 0);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandCount, 0);

    /* A wrong length is refused for each command that checks it, and an unknown code is an error. */
    memset(&CROSSLINK_AppData.HkTelemetryPkt, 0, sizeof(CROSSLINK_AppData.HkTelemetryPkt));
    CFE_MSG_FcnCode_t Codes[] = {CROSSLINK_NOOP_CC, CROSSLINK_RESET_COUNTERS_CC, CROSSLINK_ENABLE_CC, CROSSLINK_DISABLE_CC};
    for (uint32 i = 0; i < sizeof(Codes) / sizeof(Codes[0]); i++)
    {
        UT_Deliver(CROSSLINK_CMD_MID, Codes[i], sizeof(CROSSLINK_NoArgs_cmd_t) + 4);
        CROSSLINK_ProcessGroundCommand();
    }
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount, 4);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_CMD_ERR_EID);
    UT_Deliver(CROSSLINK_CMD_MID, 99, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessGroundCommand();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount, 5);
}

void Test_CROSSLINK_ProcessTelemetryRequest(void)
{
    UT_CheckEvent_t EventTest;

    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    UT_Deliver(CROSSLINK_REQ_HK_MID, CROSSLINK_REQ_HK_TLM, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessTelemetryRequest();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 1);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_DEVICE_TLM_ERR_EID);
    UT_Deliver(CROSSLINK_REQ_HK_MID, 77, sizeof(CROSSLINK_NoArgs_cmd_t));
    CROSSLINK_ProcessTelemetryRequest();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount, 1);
}

void Test_CROSSLINK_StartAndStop(void)
{
    UT_CheckEvent_t EventTest;

    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    CROSSLINK_AppData.HkTelemetryPkt.NumLinks = CROSSLINK_CFG_NUM_LINKS;

    /* Success: the radio and one socket for each link plus the sending socket are open, and every link starts up. */
    UT_TEST_FUNCTION_RC(CROSSLINK_Start(), OS_SUCCESS);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_ENABLED);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.ContactsUp, 0x03);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketOpen)), CROSSLINK_CFG_NUM_LINKS + 1);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketBind)), CROSSLINK_CFG_NUM_LINKS);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_DISABLE_INF_EID);
    CROSSLINK_Stop();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_DISABLED);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_close)), CROSSLINK_CFG_NUM_LINKS + 1);
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);

    /* Stopping again closes no sockets twice. */
    CROSSLINK_Stop();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_close)), CROSSLINK_CFG_NUM_LINKS + 1);

    /* The radio will not open. */
    UT_ResetState(0);
    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    CROSSLINK_AppData.HkTelemetryPkt.NumLinks = CROSSLINK_CFG_NUM_LINKS;
    UT_SetDefaultReturnValue(UT_KEY(uart_init_port), OS_ERROR);
    UT_TEST_FUNCTION_RC(CROSSLINK_Start(), OS_ERROR);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketOpen)), 0);

    /* The sending socket will not open, or a listening socket cannot bind: the radio is closed again. */
    UT_ResetState(0);
    UT_SetDeferredRetcode(UT_KEY(OS_SocketOpen), 1, OS_ERROR);
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_SOCKET_ERR_EID);
    UT_TEST_FUNCTION_RC(CROSSLINK_Start(), OS_ERROR);
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(uart_close_port)), 1);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_close)), 0); /* nothing was open to close */
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled, CROSSLINK_DEVICE_DISABLED);

    UT_ResetState(0);
    UT_SetDeferredRetcode(UT_KEY(OS_SocketBind), 2, OS_ERROR);
    UT_TEST_FUNCTION_RC(CROSSLINK_Start(), OS_ERROR);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_close)), 3); /* both listening sockets and the sending one */

    /* The radio will not close. */
    UT_ResetState(0);
    CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled = CROSSLINK_DEVICE_ENABLED;
    UT_SetDefaultReturnValue(UT_KEY(uart_close_port), OS_ERROR);
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_UART_CLOSE_ERR_EID);
    CROSSLINK_Stop();
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
}

void Test_CROSSLINK_Pump(void)
{
    /* A disabled device moves nothing. */
    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    ResetScripts();
    UseScripts();
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketRecvFrom)), 0);

    /* Enabled with BPNode having sent one bundle on link 1 and the radio holding two frames for BPNode. */
    EnableForTest();
    RecvScript[0] = 0;  /* link 0: nothing */
    RecvScript[1] = 40; /* link 1: a bundle, then nothing */
    FrameScript[0].Link = 0; FrameScript[0].Length = 30;
    FrameScript[1].Link = 1; FrameScript[1].Length = 20;
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(TxExchanges, 1);
    UtAssert_UINT32_EQ(LastTxLink, 1);
    UtAssert_UINT32_EQ(LastTxLength, 40);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesSent, 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesReceived, 2);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketSendTo)), 2);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.LinksUp, 0x03);

    /* A burst is limited so it cannot hold the scheduler: the rest waits for the next pass. */
    EnableForTest();
    for (uint32 i = 0; i < SCRIPT_LENGTH; i++)
    {
        RecvScript[i] = 10;
        FrameScript[i].Link = 0;
        FrameScript[i].Length = 10;
    }
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(TxExchanges, CROSSLINK_MAX_FRAMES_PER_PUMP * CROSSLINK_CFG_NUM_LINKS); /* the limit is per link */
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesReceived, CROSSLINK_MAX_FRAMES_PER_PUMP);

    /* A bundle longer than the radio carries is dropped and counted. */
    UT_CheckEvent_t EventTest;
    EnableForTest();
    RecvScript[0] = CROSSLINK_DEVICE_MAX_PAYLOAD + 1;
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_OVERSIZE_ERR_EID);
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesOversized, 1);
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(TxExchanges, 0);

    /* A failed exchange is counted and reported, and nothing is passed on. */
    EnableForTest();
    RecvScript[0] = 10;
    UT_SetDefaultReturnValue(UT_KEY(CROSSLINK_Exchange), OS_ERROR);
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_EXCHANGE_ERR_EID);
    CROSSLINK_Pump();
    UtAssert_True(CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount >= 1, "device errors counted");
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesSent, 0);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketSendTo)), 0);

    /* A frame for a link that does not exist, or with no payload, is not passed to BPNode. */
    UT_ResetState(0);
    EnableForTest();
    FrameScript[0].Link = 7;  FrameScript[0].Length = 10;
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(OS_SocketSendTo)), 0);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.FramesReceived, 0);
}

void Test_CROSSLINK_PumpWithNoLinks(void)
{
    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled = CROSSLINK_DEVICE_ENABLED;
    CROSSLINK_AppData.HkTelemetryPkt.NumLinks      = 0;
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CROSSLINK_Exchange)), 0);
}

void Test_CROSSLINK_FollowLinks(void)
{
    UT_CheckEvent_t EventTest;

    EnableForTest();
    UT_CheckEvent_Setup(&EventTest, CROSSLINK_LINK_INF_EID);

    /* No change, no command. */
    CROSSLINK_FollowLinks(0x03);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 0);

    /* Link 1 goes down: BPNode's contact for it is stopped. */
    CROSSLINK_FollowLinks(0x01);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.ContactsUp, 0x01);
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);

    /* Both go down, then both come back: one command for each change. */
    CROSSLINK_FollowLinks(0x00);
    CROSSLINK_FollowLinks(0x03);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 4);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.ContactsUp, 0x03);

    /* Bits beyond the links this vehicle has are ignored. */
    CROSSLINK_FollowLinks(0xFF);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 4);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.ContactsUp, 0x03);
}

void Test_CROSSLINK_FollowLinks_FromThePump(void)
{
    /* The radio reports link 0 down on an exchange, so the pump stops BPNode's contact for it. */
    EnableForTest();
    LinksUpReported = 0x02;
    CROSSLINK_Pump();
    UtAssert_UINT32_EQ(CROSSLINK_AppData.ContactsUp, 0x02);
    UtAssert_UINT32_EQ(UT_GetStubCount(UT_KEY(CFE_SB_TransmitMsg)), 1);
}

void Test_CROSSLINK_VerifyCmdLength(void)
{
    UT_CheckEvent_t EventTest;
    size_t          Size = sizeof(CROSSLINK_NoArgs_cmd_t);

    memset(&CROSSLINK_AppData, 0, sizeof(CROSSLINK_AppData));
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_NOOP_CC, Size);
    UT_TEST_FUNCTION_RC(CROSSLINK_VerifyCmdLength(NULL, sizeof(CROSSLINK_NoArgs_cmd_t)), OS_SUCCESS);

    UT_CheckEvent_Setup(&EventTest, CROSSLINK_LEN_ERR_EID);
    UT_Deliver(CROSSLINK_CMD_MID, CROSSLINK_NOOP_CC, Size);
    UT_TEST_FUNCTION_RC(CROSSLINK_VerifyCmdLength(NULL, sizeof(CROSSLINK_NoArgs_cmd_t) + 1), OS_ERROR);
    UtAssert_UINT32_EQ(EventTest.MatchCount, 1);
    UtAssert_UINT32_EQ(CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount, 1);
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
    ADD_TEST(CROSSLINK_AppMain);
    ADD_TEST(CROSSLINK_AppInit);
    ADD_TEST(CROSSLINK_ProcessCommandPacket);
    ADD_TEST(CROSSLINK_ProcessGroundCommand);
    ADD_TEST(CROSSLINK_ProcessTelemetryRequest);
    ADD_TEST(CROSSLINK_StartAndStop);
    ADD_TEST(CROSSLINK_Pump);
    ADD_TEST(CROSSLINK_PumpWithNoLinks);
    ADD_TEST(CROSSLINK_FollowLinks);
    ADD_TEST(CROSSLINK_FollowLinks_FromThePump);
    ADD_TEST(CROSSLINK_VerifyCmdLength);
}
