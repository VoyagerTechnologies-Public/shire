#include "crosslink_app.h"

CROSSLINK_AppData_t CROSSLINK_AppData;

/*
** Application entry point and main process loop
*/
void CROSSLINK_AppMain(void)
{
    int32 status = OS_SUCCESS;

    /*
    ** Create the first performance log entry
    */
    CFE_ES_PerfLogEntry(CROSSLINK_PERF_ID);

    /*
    ** Perform application initialization
    */
    status = CROSSLINK_AppInit();
    if (status != CFE_SUCCESS)
    {
        CROSSLINK_AppData.RunStatus = CFE_ES_RunStatus_APP_ERROR;
    }

    /*
    ** Main loop
    */
    while (CFE_ES_RunLoop(&CROSSLINK_AppData.RunStatus) == true)
    {
        /*
        ** Performance log exit stamp
        */
        CFE_ES_PerfLogExit(CROSSLINK_PERF_ID);

        /*
        ** Pend on the arrival of the next software bus message
        ** Note that this is the standard, but timeouts are available
        */
        status = CFE_SB_ReceiveBuffer((CFE_SB_Buffer_t **)&CROSSLINK_AppData.MsgPtr, CROSSLINK_AppData.CmdPipe, CFE_SB_PEND_FOREVER);

        /*
        ** Begin performance metrics on anything after this line.
        */
        CFE_ES_PerfLogEntry(CROSSLINK_PERF_ID);

        /*
        ** If the CFE_SB_ReceiveBuffer was successful, then continue to process the command packet
        ** If not, then exit the application in error.
        ** Note that a SB read error should not always result in an app quitting.
        */
        if (status == CFE_SUCCESS)
        {
            CROSSLINK_ProcessCommandPacket();
        }
        else
        {
            CFE_EVS_SendEvent(CROSSLINK_PIPE_ERR_EID, CFE_EVS_EventType_ERROR, "CROSSLINK: SB Pipe Read Error = %d",
                              (int)status);
            CROSSLINK_AppData.RunStatus = CFE_ES_RunStatus_APP_ERROR;
        }
    }

    /*
    ** Disable component, which cleans up the interface, upon exit
    */
    if (CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled == CROSSLINK_DEVICE_ENABLED)
    {
        CROSSLINK_Disable();
    }

    /*
    ** Performance log exit stamp
    */
    CFE_ES_PerfLogExit(CROSSLINK_PERF_ID);

    /*
    ** Exit the application
    */
    CFE_ES_ExitApp(CROSSLINK_AppData.RunStatus);
}

/*
** Initialize application
*/
int32 CROSSLINK_AppInit(void)
{
    int32 status = OS_SUCCESS;

    CROSSLINK_AppData.RunStatus = CFE_ES_RunStatus_APP_RUN;

    /*
    ** Register the events
    */
    status = CFE_EVS_Register(NULL, 0, CFE_EVS_EventFilter_BINARY); /* as default, no filters are used */
    if (status != CFE_SUCCESS)
    {
        CFE_ES_WriteToSysLog("CROSSLINK: Error registering for event services: 0x%08X\n", (unsigned int)status);
        return status;
    }

    /*
    ** Create the Software Bus command pipe
    */
    status = CFE_SB_CreatePipe(&CROSSLINK_AppData.CmdPipe, CROSSLINK_PIPE_DEPTH, "CROSSLINK_CMD_PIPE");
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CROSSLINK_PIPE_ERR_EID, CFE_EVS_EventType_ERROR, "Error Creating SB Pipe,RC=0x%08X",
                          (unsigned int)status);
        return status;
    }

    /*
    ** Subscribe to ground commands
    */
    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CROSSLINK_CMD_MID), CROSSLINK_AppData.CmdPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CROSSLINK_SUB_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Error Subscribing to HK Gnd Cmds, MID=0x%04X, RC=0x%08X", CROSSLINK_CMD_MID,
                          (unsigned int)status);
        return status;
    }

    /*
    ** Subscribe to the scheduler's frame exchange messages
    */
    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CROSSLINK_PUMP_MID), CROSSLINK_AppData.CmdPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CROSSLINK_SUB_REQ_HK_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Error Subscribing to frame exchange, MID=0x%04X, RC=0x%08X", CROSSLINK_PUMP_MID,
                          (unsigned int)status);
        return status;
    }

    /*
    ** Subscribe to housekeeping (hk) message requests
    */
    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CROSSLINK_REQ_HK_MID), CROSSLINK_AppData.CmdPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CROSSLINK_SUB_REQ_HK_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Error Subscribing to HK Request, MID=0x%04X, RC=0x%08X", CROSSLINK_REQ_HK_MID,
                          (unsigned int)status);
        return status;
    }

    /*
    ** Initialize the published HK message - this HK message will contain the
    ** telemetry that has been defined in the CROSSLINK_Hk_tlm_t for this app.
    */
    CFE_MSG_Init(CFE_MSG_PTR(CROSSLINK_AppData.HkTelemetryPkt.TlmHeader), CFE_SB_ValueToMsgId(CROSSLINK_HK_TLM_MID),
                 CROSSLINK_HK_TLM_LNGTH);

    /*
    ** Reset all counters during application initialization
    */
    CROSSLINK_ResetCounters();

    /*
    ** Initialize application data
    ** Note that counters are excluded as they were reset in the previous code block
    */
    CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount = 0;
    CROSSLINK_AppData.HkTelemetryPkt.DeviceCount      = 0;
    CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled    = CROSSLINK_DEVICE_DISABLED;
    CROSSLINK_AppData.HkTelemetryPkt.NumLinks         = (uint8)CROSSLINK_CFG_NUM_LINKS;

    /*
    ** The crosslink carries BPNode's bundles from boot, so it starts without a ground command. If it cannot start,
    ** the event says why and the ground can try again with the enable command.
    */
    (void)CROSSLINK_Start();

    /*
     ** Send an information event that the app has initialized.
     ** This is useful for debugging the loading of individual applications.
     */
    status = CFE_EVS_SendEvent(CROSSLINK_STARTUP_INF_EID, CFE_EVS_EventType_INFORMATION,
                               "CROSSLINK App Initialized. Version %d.%d.%d.%d", CROSSLINK_MAJOR_VERSION,
                               CROSSLINK_MINOR_VERSION, CROSSLINK_REVISION, CROSSLINK_MISSION_REV);
    if (status != CFE_SUCCESS)
    {
        CFE_ES_WriteToSysLog("CROSSLINK: Error sending initialization event: 0x%08X\n", (unsigned int)status);
    }
    return status;
}

/*
** Process packets received on the CROSSLINK command pipe
*/
void CROSSLINK_ProcessCommandPacket(void)
{
    CFE_SB_MsgId_t MsgId = CFE_SB_INVALID_MSG_ID;
    CFE_MSG_GetMsgId(CROSSLINK_AppData.MsgPtr, &MsgId);
    switch (CFE_SB_MsgIdToValue(MsgId))
    {
        /*
        ** Ground Commands with command codes fall under the CROSSLINK_CMD_MID (Message ID)
        */
        case CROSSLINK_CMD_MID:
            CROSSLINK_ProcessGroundCommand();
            break;

        /*
        ** Housekeeping requests with command codes fall under the CROSSLINK_REQ_HK_MID (Message ID)
        */
        case CROSSLINK_REQ_HK_MID:
            CROSSLINK_ProcessTelemetryRequest();
            break;

        /*
        ** The scheduler asks for one frame exchange with the radio
        */
        case CROSSLINK_PUMP_MID:
            CROSSLINK_Pump();
            break;

        /*
        ** All other invalid messages that this app doesn't recognize,
        ** increment the command error counter and log as an error event.
        */
        default:
            /* Increment the command error counter upon receipt of an invalid command packet */
            CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount++;

            /* Send event failure to the console*/
            CFE_EVS_SendEvent(CROSSLINK_PROCESS_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                              "CROSSLINK: Invalid command packet, MID = 0x%x", CFE_SB_MsgIdToValue(MsgId));
            break;
    }
    return;
}

/*
** Process ground commands
*/
void CROSSLINK_ProcessGroundCommand(void)
{
    CFE_SB_MsgId_t    MsgId       = CFE_SB_INVALID_MSG_ID;
    CFE_MSG_FcnCode_t CommandCode = 0;

    /*
    ** MsgId is only needed if the command code is not recognized. See default case
    */
    CFE_MSG_GetMsgId(CROSSLINK_AppData.MsgPtr, &MsgId);

    /*
    ** Ground Commands, by definition, have a command code (_CC) associated with them
    ** Pull this command code from the message and then process
    */
    CFE_MSG_GetFcnCode(CROSSLINK_AppData.MsgPtr, &CommandCode);
    switch (CommandCode)
    {
        /*
        ** NOOP Command
        */
        case CROSSLINK_NOOP_CC:
            if (CROSSLINK_VerifyCmdLength(CROSSLINK_AppData.MsgPtr, sizeof(CROSSLINK_NoArgs_cmd_t)) == OS_SUCCESS)
            {
                CROSSLINK_AppData.HkTelemetryPkt.CommandCount++;
                CFE_EVS_SendEvent(CROSSLINK_CMD_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION,
                                  "CROSSLINK: NOOP command received");
            }
            break;

        /*
        ** Reset Counters Command
        */
        case CROSSLINK_RESET_COUNTERS_CC:
            if (CROSSLINK_VerifyCmdLength(CROSSLINK_AppData.MsgPtr, sizeof(CROSSLINK_NoArgs_cmd_t)) == OS_SUCCESS)
            {
                CROSSLINK_ResetCounters();
            }
            break;

        /*
        ** Enable Command
        */
        case CROSSLINK_ENABLE_CC:
            if (CROSSLINK_VerifyCmdLength(CROSSLINK_AppData.MsgPtr, sizeof(CROSSLINK_NoArgs_cmd_t)) == OS_SUCCESS)
            {
                CROSSLINK_Enable();
            }
            break;

        /*
        ** Disable Command
        */
        case CROSSLINK_DISABLE_CC:
            if (CROSSLINK_VerifyCmdLength(CROSSLINK_AppData.MsgPtr, sizeof(CROSSLINK_NoArgs_cmd_t)) == OS_SUCCESS)
            {
                CROSSLINK_Disable();
            }
            break;

        /*
        ** Invalid Command Codes
        */
        default:
            /* Increment the command error counter upon receipt of an invalid command */
            CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount++;

            /* Send invalid command code failure to the console */
            CFE_EVS_SendEvent(CROSSLINK_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                              "CROSSLINK: Invalid command code for packet, MID = 0x%x, cmdCode = 0x%x",
                              CFE_SB_MsgIdToValue(MsgId), CommandCode);
            break;
    }
    return;
}

/*
** Process Telemetry Request - Triggered in response to a telemetry request
*/
void CROSSLINK_ProcessTelemetryRequest(void)
{
    CFE_SB_MsgId_t    MsgId       = CFE_SB_INVALID_MSG_ID;
    CFE_MSG_FcnCode_t CommandCode = 0;

    /* MsgId is only needed if the command code is not recognized. See default case */
    CFE_MSG_GetMsgId(CROSSLINK_AppData.MsgPtr, &MsgId);

    /* Pull this command code from the message and then process */
    CFE_MSG_GetFcnCode(CROSSLINK_AppData.MsgPtr, &CommandCode);
    switch (CommandCode)
    {
        case CROSSLINK_REQ_HK_TLM:
            CROSSLINK_ReportHousekeeping();
            break;

        /*
        ** Invalid Command Codes
        */
        default:
            /* Increment the error counter upon receipt of an invalid command */
            CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount++;

            /* Send invalid command code failure to the console */
            CFE_EVS_SendEvent(CROSSLINK_DEVICE_TLM_ERR_EID, CFE_EVS_EventType_ERROR,
                              "CROSSLINK: Invalid command code for packet, MID = 0x%x, cmdCode = 0x%x",
                              CFE_SB_MsgIdToValue(MsgId), CommandCode);
            break;
    }
    return;
}

/*
** Report Application Housekeeping
*/
void CROSSLINK_ReportHousekeeping(void)
{
    /* Time stamp and publish housekeeping telemetry */
    CFE_SB_TimeStampMsg((CFE_MSG_Message_t *)&CROSSLINK_AppData.HkTelemetryPkt);
    CFE_SB_TransmitMsg((CFE_MSG_Message_t *)&CROSSLINK_AppData.HkTelemetryPkt, true);
    return;
}

/*
** Reset all global counter variables
*/
void CROSSLINK_ResetCounters(void)
{
    CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount = 0;
    CROSSLINK_AppData.HkTelemetryPkt.CommandCount      = 0;
    CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount  = 0;
    CROSSLINK_AppData.HkTelemetryPkt.DeviceCount       = 0;
    CROSSLINK_AppData.HkTelemetryPkt.FramesSent        = 0;
    CROSSLINK_AppData.HkTelemetryPkt.FramesReceived    = 0;
    CROSSLINK_AppData.HkTelemetryPkt.FramesOversized   = 0;

    CFE_EVS_SendEvent(CROSSLINK_CMD_RESET_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CROSSLINK: RESET counters command received");
    return;
}

/*
** Close the sockets that face BPNode
*/
static void CROSSLINK_CloseSockets(void)
{
    if (CROSSLINK_AppData.SocketsOpen != 0U)
    {
        for (uint8 i = 0; i < CROSSLINK_AppData.HkTelemetryPkt.NumLinks; i++)
        {
            (void)OS_close(CROSSLINK_AppData.ListenSocket[i]);
        }
        (void)OS_close(CROSSLINK_AppData.SendSocket);
        CROSSLINK_AppData.SocketsOpen = 0;
    }
}

/*
** Open the sockets that face BPNode: one listening on each contact's out port, and one for sending to the in ports.
** BPNode's contacts are on the loopback interface, which only this vehicle's flight software can reach.
*/
static int32 CROSSLINK_OpenSockets(void)
{
    static const crosslink_cfg_link_t links[] = CROSSLINK_CFG_LINKS;
    int32                             status;
    uint8                             opened = 0;
    bool                              send_socket_open;

    if (CROSSLINK_CFG_NUM_LINKS == 0)
    {
        return OS_SUCCESS;
    }

    status           = OS_SocketOpen(&CROSSLINK_AppData.SendSocket, OS_SocketDomain_INET, OS_SocketType_DATAGRAM);
    send_socket_open = (status == OS_SUCCESS);
    for (uint8 i = 0; status == OS_SUCCESS && i < CROSSLINK_AppData.HkTelemetryPkt.NumLinks; i++)
    {
        OS_SockAddr_t listen_address;

        (void)OS_SocketAddrInit(&CROSSLINK_AppData.BpnodeAddress[i], OS_SocketDomain_INET);
        (void)OS_SocketAddrFromString(&CROSSLINK_AppData.BpnodeAddress[i], CROSSLINK_LOOPBACK_ADDRESS);
        (void)OS_SocketAddrSetPort(&CROSSLINK_AppData.BpnodeAddress[i], links[i].bpnode_in_port);

        (void)OS_SocketAddrInit(&listen_address, OS_SocketDomain_INET);
        (void)OS_SocketAddrFromString(&listen_address, CROSSLINK_LOOPBACK_ADDRESS);
        (void)OS_SocketAddrSetPort(&listen_address, links[i].bpnode_out_port);

        status = OS_SocketOpen(&CROSSLINK_AppData.ListenSocket[i], OS_SocketDomain_INET, OS_SocketType_DATAGRAM);
        if (status == OS_SUCCESS)
        {
            opened++;
            status = OS_SocketBind(CROSSLINK_AppData.ListenSocket[i], &listen_address);
        }
    }

    if (status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CROSSLINK_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CROSSLINK: Could not open the sockets for BPNode, error %d", (int)status);
        for (uint8 i = 0; i < opened; i++)
        {
            (void)OS_close(CROSSLINK_AppData.ListenSocket[i]);
        }
        if (send_socket_open)
        {
            (void)OS_close(CROSSLINK_AppData.SendSocket);
        }
        return status;
    }
    CROSSLINK_AppData.SocketsOpen = 1;
    return OS_SUCCESS;
}

/*
** Open the radio and the sockets, and mark the device enabled
*/
int32 CROSSLINK_Start(void)
{
    int32 status;

    CROSSLINK_AppData.CrosslinkUart.deviceString  = CROSSLINK_CFG_STRING;
    CROSSLINK_AppData.CrosslinkUart.handle        = CROSSLINK_CFG_HANDLE;
    CROSSLINK_AppData.CrosslinkUart.isOpen        = PORT_CLOSED;
    CROSSLINK_AppData.CrosslinkUart.baud          = CROSSLINK_CFG_BAUDRATE_HZ;
    CROSSLINK_AppData.CrosslinkUart.access_option = uart_access_flag_RDWR;
    status = uart_init_port(&CROSSLINK_AppData.CrosslinkUart);
    if (status != OS_SUCCESS)
    {
        CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount++;
        CFE_EVS_SendEvent(CROSSLINK_UART_INIT_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CROSSLINK: Device UART port initialization error %d", status);
        return status;
    }

    status = CROSSLINK_OpenSockets();
    if (status != OS_SUCCESS)
    {
        CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount++;
        (void)uart_close_port(&CROSSLINK_AppData.CrosslinkUart);
        return status;
    }

    /* BPNode starts every contact at boot, so every link begins up until the radio says otherwise. */
    CROSSLINK_AppData.ContactsUp = (uint8)((1U << CROSSLINK_AppData.HkTelemetryPkt.NumLinks) - 1U);
    CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled = CROSSLINK_DEVICE_ENABLED;
    CROSSLINK_AppData.HkTelemetryPkt.DeviceCount++;
    CFE_EVS_SendEvent(CROSSLINK_ENABLE_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CROSSLINK: Device enabled successfully with %u link(s)",
                      (unsigned int)CROSSLINK_AppData.HkTelemetryPkt.NumLinks);
    return OS_SUCCESS;
}

/*
** Close the sockets and the radio, and mark the device disabled
*/
void CROSSLINK_Stop(void)
{
    int32 status;

    CROSSLINK_CloseSockets();
    status = uart_close_port(&CROSSLINK_AppData.CrosslinkUart);
    CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled = CROSSLINK_DEVICE_DISABLED;
    if (status == OS_SUCCESS)
    {
        CROSSLINK_AppData.HkTelemetryPkt.DeviceCount++;
        CFE_EVS_SendEvent(CROSSLINK_DISABLE_INF_EID, CFE_EVS_EventType_INFORMATION,
                          "CROSSLINK: Device disabled successfully");
    }
    else
    {
        CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount++;
        CFE_EVS_SendEvent(CROSSLINK_UART_CLOSE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CROSSLINK: Device UART port close error %d", status);
    }
}

/*
** Enable component
*/
void CROSSLINK_Enable(void)
{
    if (CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled == CROSSLINK_DEVICE_DISABLED)
    {
        CROSSLINK_AppData.HkTelemetryPkt.CommandCount++;
        (void)CROSSLINK_Start();
    }
    else
    {
        CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount++;
        CFE_EVS_SendEvent(CROSSLINK_ENABLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CROSSLINK: Device enable failed, already enabled");
    }
    return;
}

/*
** Disable component
*/
void CROSSLINK_Disable(void)
{
    if (CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled == CROSSLINK_DEVICE_ENABLED)
    {
        CROSSLINK_AppData.HkTelemetryPkt.CommandCount++;
        CROSSLINK_Stop();
    }
    else
    {
        CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount++;
        CFE_EVS_SendEvent(CROSSLINK_DISABLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CROSSLINK: Device disable failed, already disabled");
    }
    return;
}

/*
** Start or stop BPNode's contact for a link. A stopped contact sends nothing, so BPNode holds the bundles for it
** until the link returns instead of sending them into a link that cannot carry them.
*/
static void CROSSLINK_SetContact(uint8 link, bool up)
{
    CROSSLINK_BpnodeContactCmd_t cmd;

    CFE_MSG_Init(CFE_MSG_PTR(cmd.CommandHeader), CFE_SB_ValueToMsgId(BPNODE_CMD_MID), sizeof(cmd));
    CFE_MSG_SetFcnCode(CFE_MSG_PTR(cmd.CommandHeader), up ? BPNODE_CONTACT_START_CC : BPNODE_CONTACT_STOP_CC);
    cmd.ContactId = link;
    CFE_MSG_GenerateChecksum(CFE_MSG_PTR(cmd.CommandHeader));
    (void)CFE_SB_TransmitMsg(CFE_MSG_PTR(cmd.CommandHeader), true);
}

/*
** Keep BPNode's contacts in step with the links the radio reports up.
*/
void CROSSLINK_FollowLinks(uint8 links_up)
{
    for (uint8 link = 0; link < CROSSLINK_AppData.HkTelemetryPkt.NumLinks; link++)
    {
        uint8 bit = (uint8)(1U << link);

        if ((links_up & bit) != (CROSSLINK_AppData.ContactsUp & bit))
        {
            CROSSLINK_SetContact(link, (links_up & bit) != 0U);
            CFE_EVS_SendEvent(CROSSLINK_LINK_INF_EID, CFE_EVS_EventType_INFORMATION, "CROSSLINK: Link %u is %s",
                              (unsigned int)link, (links_up & bit) != 0U ? "up" : "down");
        }
    }
    CROSSLINK_AppData.ContactsUp = (uint8)(links_up & (uint8)((1U << CROSSLINK_AppData.HkTelemetryPkt.NumLinks) - 1U));
}

/*
** One exchange with the radio: send a frame for a crosslink (or none), and pass any frame that has come due on to
** BPNode. Returns true when the radio had a frame for BPNode, which means another may be waiting.
*/
static bool CROSSLINK_ExchangeOnce(uint8 link, const uint8 *payload, uint16 length)
{
    crosslink_device_frame_t rx;
    uint8                    rx_payload[CROSSLINK_DEVICE_MAX_PAYLOAD];

    if (CROSSLINK_Exchange(&CROSSLINK_AppData.CrosslinkUart, link, payload, length, &rx, rx_payload) != OS_SUCCESS)
    {
        CROSSLINK_AppData.HkTelemetryPkt.DeviceErrorCount++;
        CFE_EVS_SendEvent(CROSSLINK_EXCHANGE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CROSSLINK: Frame exchange with the radio failed");
        return false;
    }

    CROSSLINK_AppData.HkTelemetryPkt.DeviceCount++;
    CROSSLINK_AppData.HkTelemetryPkt.LinksUp = rx.up_mask;
    CROSSLINK_FollowLinks(rx.up_mask);
    if (length > 0U)
    {
        CROSSLINK_AppData.HkTelemetryPkt.FramesSent++;
    }

    if (rx.link < CROSSLINK_AppData.HkTelemetryPkt.NumLinks && rx.length > 0U)
    {
        CROSSLINK_AppData.HkTelemetryPkt.FramesReceived++;
        (void)OS_SocketSendTo(CROSSLINK_AppData.SendSocket, rx_payload, rx.length,
                              &CROSSLINK_AppData.BpnodeAddress[rx.link]);
        return true;
    }
    return false;
}

/*
** Move frames between BPNode and the radio. Everything BPNode has sent since the last time goes to the radio, then
** whatever the radio has delivered goes to BPNode.
*/
void CROSSLINK_Pump(void)
{
    uint8 buffer[CROSSLINK_DEVICE_MAX_PAYLOAD + 1U];

    if (CROSSLINK_AppData.HkTelemetryPkt.DeviceEnabled != CROSSLINK_DEVICE_ENABLED ||
        CROSSLINK_AppData.HkTelemetryPkt.NumLinks == 0U)
    {
        return;
    }

    for (uint8 link = 0; link < CROSSLINK_AppData.HkTelemetryPkt.NumLinks; link++)
    {
        for (uint8 sent = 0; sent < CROSSLINK_MAX_FRAMES_PER_PUMP; sent++)
        {
            /* A zero timeout asks only for what is already waiting. One byte of headroom shows an oversized bundle. */
            int32 bytes = OS_SocketRecvFrom(CROSSLINK_AppData.ListenSocket[link], buffer, sizeof(buffer), NULL, OS_CHECK);

            if (bytes <= 0)
            {
                break;
            }
            if (bytes > (int32)CROSSLINK_DEVICE_MAX_PAYLOAD)
            {
                CROSSLINK_AppData.HkTelemetryPkt.FramesOversized++;
                CFE_EVS_SendEvent(CROSSLINK_OVERSIZE_ERR_EID, CFE_EVS_EventType_ERROR,
                                  "CROSSLINK: Dropped a %d byte bundle, the radio carries at most %u",
                                  (int)bytes, (unsigned int)CROSSLINK_DEVICE_MAX_PAYLOAD);
                continue;
            }
            (void)CROSSLINK_ExchangeOnce(link, buffer, (uint16)bytes);
        }
    }

    /* Whatever has come due on any link, up to the same limit. */
    for (uint8 received = 0; received < CROSSLINK_MAX_FRAMES_PER_PUMP; received++)
    {
        if (!CROSSLINK_ExchangeOnce(CROSSLINK_DEVICE_NO_LINK, NULL, 0U))
        {
            break;
        }
    }
}

/*
** Verify command packet length matches expected
*/
int32 CROSSLINK_VerifyCmdLength(CFE_MSG_Message_t *msg, uint16 expected_length)
{
    int32             status        = OS_SUCCESS;
    CFE_SB_MsgId_t    msg_id        = CFE_SB_INVALID_MSG_ID;
    CFE_MSG_FcnCode_t cmd_code      = 0;
    size_t            actual_length = 0;

    CFE_MSG_GetSize(msg, &actual_length);
    if (expected_length != actual_length)
    {
        CFE_MSG_GetMsgId(msg, &msg_id);
        CFE_MSG_GetFcnCode(msg, &cmd_code);

        CFE_EVS_SendEvent(CROSSLINK_LEN_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Invalid msg length: ID = 0x%X,  CC = %d, Len = %zu, Expected = %d",
                          CFE_SB_MsgIdToValue(msg_id), cmd_code, actual_length, expected_length);

        status = OS_ERROR;

        /* Increment the command error counter upon receipt of an invalid command length */
        CROSSLINK_AppData.HkTelemetryPkt.CommandErrorCount++;
    }
    return status;
}
