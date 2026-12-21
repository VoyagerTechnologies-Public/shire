#ifndef _CROSSLINK_DEVICE_H_
#define _CROSSLINK_DEVICE_H_

/*
** Required header files.
*/
#include <stddef.h>
#include <stdint.h>

#include "device_cfg.h"
#ifndef CFE_TABLE_BUILD
#include "hwlib.h"
#endif

/*
** Wire format of the crosslink radio's UART
**
** The flight software sends one request and reads one response, both framed the same way:
**
**   0xC0 0xFF | command | link | up_mask | length (2 bytes, big endian) | payload | 0xFE 0xFE
**
** In a request, `link` is the crosslink that should carry the payload and `length` may be zero to only ask what has
** arrived. The response carries at most one received frame: `link` is the crosslink it arrived on (or
** CROSSLINK_DEVICE_NO_LINK when nothing was due) and `up_mask` has a bit set for each crosslink currently up.
*/
#define CROSSLINK_DEVICE_HDR_0 0xC0
#define CROSSLINK_DEVICE_HDR_1 0xFF

#define CROSSLINK_DEVICE_EXCHANGE_CMD 0x01

#define CROSSLINK_DEVICE_TRAILER_0 0xFE
#define CROSSLINK_DEVICE_TRAILER_1 0xFE

#define CROSSLINK_DEVICE_NO_LINK     0xFF
#define CROSSLINK_DEVICE_HEADER_LEN  7U
#define CROSSLINK_DEVICE_TRAILER_LEN 2U
/* Large enough for an encapsulated bundle, and a whole frame fits the simulated transport's 4096 byte buffer. */
#define CROSSLINK_DEVICE_MAX_PAYLOAD 2048U
#define CROSSLINK_DEVICE_MAX_FRAME \
    (CROSSLINK_DEVICE_HEADER_LEN + CROSSLINK_DEVICE_MAX_PAYLOAD + CROSSLINK_DEVICE_TRAILER_LEN)
#define CROSSLINK_DEVICE_MAX_LINKS 8U

/* One scripted disruption of a link, in simulated nanoseconds (type: 0 outage, 1 drop, 2 delay). */
typedef struct
{
    uint8_t  type;
    uint64_t start_ns;
    uint64_t end_ns;
    uint32_t drop_ppm;
    uint64_t delay_ns;
} crosslink_cfg_disruption_t;

#define CROSSLINK_CFG_MAX_DISRUPTIONS 8U

/* One crosslink, as rendered into device_cfg.h by the orchestrator. The flight software uses the loopback ports of
 * its BPNode contact, and the simulator uses the rest. */
typedef struct
{
    uint8_t                    peer_index;      /* the neighbor's position in the constellation */
    char                       peer_address[16]; /* the neighbor's simulator on the crosslink network */
    uint16_t                   bpnode_in_port;  /* BPNode listens here, for frames that arrive */
    uint16_t                   bpnode_out_port; /* BPNode sends here, for frames to transmit */
    double                     max_range_m;     /* 0 for no limit */
    uint64_t                   fixed_delay_ns;  /* 0 for range divided by the speed of light */
    uint32_t                   drop_ppm;
    uint32_t                   seed;            /* for this direction of the link */
    uint32_t                   num_disruptions;
    crosslink_cfg_disruption_t disruptions[CROSSLINK_CFG_MAX_DISRUPTIONS];
} crosslink_cfg_link_t;

/* A decoded frame. `payload` points into the buffer that was decoded. */
typedef struct
{
    uint8_t        cmd;
    uint8_t        link;
    uint8_t        up_mask;
    uint16_t       length;
    const uint8_t *payload;
} crosslink_device_frame_t;

/*
** Prototypes
*/

/* Writes a frame to out. Returns the frame length, or 0 if the payload or the buffer is too small. */
size_t CROSSLINK_EncodeFrame(uint8_t cmd, uint8_t link, uint8_t up_mask, const uint8_t *payload, uint16_t length,
                             uint8_t *out, size_t capacity);

/* Checks that buffer holds exactly one well formed frame and describes it. Returns 0 or -1. */
int32_t CROSSLINK_DecodeFrame(const uint8_t *buffer, size_t length, crosslink_device_frame_t *frame);

#ifndef CFE_TABLE_BUILD
/* One transaction: sends the frame to transmit on `link` (length 0 to only receive) and reads the response. The
 * response payload is copied to rx_payload (capacity CROSSLINK_DEVICE_MAX_PAYLOAD). Returns OS_SUCCESS or OS_ERROR. */
int32_t CROSSLINK_Exchange(uart_info_t *device, uint8_t link, const uint8_t *tx_payload, uint16_t tx_length,
                           crosslink_device_frame_t *rx, uint8_t *rx_payload);
#endif

#endif /* _CROSSLINK_DEVICE_H_ */
