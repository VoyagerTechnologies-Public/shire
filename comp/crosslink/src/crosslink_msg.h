#ifndef _CROSSLINK_MSG_H_
#define _CROSSLINK_MSG_H_

#include "cfe.h"
#include "crosslink_device.h"

/*
** Ground Command Codes
*/
#define CROSSLINK_NOOP_CC           0
#define CROSSLINK_RESET_COUNTERS_CC 1
#define CROSSLINK_ENABLE_CC         2
#define CROSSLINK_DISABLE_CC        3

/*
** Telemetry Request Command Codes
*/
#define CROSSLINK_REQ_HK_TLM 0

/*
** Generic "no arguments" command type definition
*/
typedef struct
{
    CFE_MSG_CommandHeader_t CmdHeader;

} CROSSLINK_NoArgs_cmd_t;

/*
** CROSSLINK housekeeping type definition
*/
typedef struct
{
    CFE_MSG_TelemetryHeader_t TlmHeader;
    uint8                     CommandErrorCount;
    uint16                    CommandCount;
    uint8                     DeviceErrorCount;
    uint16                    DeviceCount;
    uint8                     DeviceEnabled;

    /*
    ** The crosslinks: how many are configured, which are up (one bit each, from the radio), and the frames that
    ** crossed between BPNode and the radio
    */
    uint8                     NumLinks;
    uint8                     LinksUp;
    uint32                    FramesSent;
    uint32                    FramesReceived;
    uint32                    FramesOversized;

} __attribute__((packed)) CROSSLINK_Hk_tlm_t;
#define CROSSLINK_HK_TLM_LNGTH sizeof(CROSSLINK_Hk_tlm_t)

#endif /* _CROSSLINK_MSG_H_ */
