#ifndef _CROSSLINK_MSGIDS_H_
#define _CROSSLINK_MSGIDS_H_

/*
** CCSDS V1 Command Message IDs (MID) must be 0x18xx
*/
#define CROSSLINK_CMD_MID 0x18FC

/*
** This MID is for commands telling the app to publish its telemetry message
*/
#define CROSSLINK_REQ_HK_MID 0x18FD

/*
** This MID is sent by the scheduler to run one frame exchange with the crosslink radio
*/
#define CROSSLINK_PUMP_MID 0x18FE

/*
** CCSDS V1 Telemetry Message IDs must be 0x08xx
*/
#define CROSSLINK_HK_TLM_MID 0x08FC

#endif /* _CROSSLINK_MSGIDS_H_ */
