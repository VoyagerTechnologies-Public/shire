#ifndef _CROSSLINK_APP_H_
#define _CROSSLINK_APP_H_

/*
** Include Files
*/
#include "cfe.h"
#include "crosslink_device.h"
#include "crosslink_events.h"
#include "crosslink_perfids.h"
#include "crosslink_msg.h"
#include "crosslink_msgids.h"
#include "crosslink_version.h"
#include "hwlib.h"

/* BPNode's command message and the codes that start and stop one of its contacts. */
#include "bpnode_fcncodes.h"
#include "bpnode_msgids.h"

/*
** Specified pipe depth - how many messages will be queued in the pipe
*/
#define CROSSLINK_PIPE_DEPTH 32

/*
** Enabled and Disabled Definitions
*/
#define CROSSLINK_DEVICE_DISABLED 0
#define CROSSLINK_DEVICE_ENABLED  1

/*
** How many frames one scheduled exchange moves in each direction. The rest wait for the next one, so a burst of
** bundles cannot hold the scheduler.
*/
#define CROSSLINK_MAX_FRAMES_PER_PUMP 8

/*
** BPNode's UDP convergence layer talks to the loopback interface.
*/
#define CROSSLINK_LOOPBACK_ADDRESS "127.0.0.1"

/*
** The command that starts or stops one BPNode contact: its command header and a contact id.
** (BPNode's own definition lives with BPLib; the crosslink does not need the rest of that header.)
*/
typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
    uint32                  ContactId;
} CROSSLINK_BpnodeContactCmd_t;

/*
** CROSSLINK global data structure
** The cFE convention is to put all global app data in a single struct.
** This struct is defined in the `crosslink_app.h` file with one global instance
** in the `.c` file.
*/
typedef struct
{
    /*
    ** Housekeeping telemetry packet
    ** Each app defines its own packet which contains its OWN telemetry
    */
    CROSSLINK_Hk_tlm_t HkTelemetryPkt; /* CROSSLINK Housekeeping Telemetry Packet */

    /*
    ** Operational data  - not reported in housekeeping
    */
    CFE_MSG_Message_t *MsgPtr;    /* Pointer to msg received on software bus */
    CFE_SB_PipeId_t    CmdPipe;   /* Pipe Id for HK command pipe */
    uint32             RunStatus; /* App run status for controlling the application state */

    /*
    ** Device protocol
    */
    uart_info_t CrosslinkUart; /* Hardware protocol definition */

    /*
    ** BPNode side. Each crosslink has a socket that BPNode's contact sends to (its out port), and frames that arrive
    ** go back to the contact's in port through the one sending socket.
    */
    osal_id_t       ListenSocket[CROSSLINK_DEVICE_MAX_LINKS];
    osal_id_t       SendSocket;
    OS_SockAddr_t   BpnodeAddress[CROSSLINK_DEVICE_MAX_LINKS];
    uint8           SocketsOpen;
    uint8           ContactsUp; /* the links whose BPNode contact is started, one bit each */

} CROSSLINK_AppData_t;

/*
** Exported Data
** Extern the global struct in the header for the Unit Test Framework (UTF).
*/
extern CROSSLINK_AppData_t CROSSLINK_AppData; /* CROSSLINK App Data */

/*
**
** Local function prototypes.
**
** Note: Except for the entry point (CROSSLINK_AppMain), these
**       functions are not called from any other source module.
*/
void  CROSSLINK_AppMain(void);
int32 CROSSLINK_AppInit(void);
void  CROSSLINK_ProcessCommandPacket(void);
void  CROSSLINK_ProcessGroundCommand(void);
void  CROSSLINK_ProcessTelemetryRequest(void);
void  CROSSLINK_ReportHousekeeping(void);
void  CROSSLINK_ResetCounters(void);
int32 CROSSLINK_Start(void);
void  CROSSLINK_Stop(void);
void  CROSSLINK_Enable(void);
void  CROSSLINK_Disable(void);
void  CROSSLINK_Pump(void);
void  CROSSLINK_FollowLinks(uint8 links_up);
int32 CROSSLINK_VerifyCmdLength(CFE_MSG_Message_t *msg, uint16 expected_length);

#endif /* _CROSSLINK_APP_H_ */
