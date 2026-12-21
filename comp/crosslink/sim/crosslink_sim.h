#ifndef CROSSLINK_SIM_H
#define CROSSLINK_SIM_H

#include <stdbool.h>
#include <stdint.h>
#include <netinet/in.h>

#include "crosslink_device.h"
#include "crosslink_link.h"
#include "simulith.h"
#include "simulith_component.h"
#include "simulith_42_context.h"
#include "simulith_42_commands.h"
#include "simulith_transport.h"

/* Status codes */
#define CROSSLINK_SIM_SUCCESS 0
#define CROSSLINK_SIM_ERROR   1

/* Backdoor command IDs. `link` is a link index, or CROSSLINK_DEVICE_NO_LINK for every link. */
#define CROSSLINK_BD_FORCE_OUTAGE 0x0001 /* payload: link, on (0 or 1) */
#define CROSSLINK_BD_SET_DROP     0x0002 /* payload: link, ppm (4 bytes big endian) */
#define CROSSLINK_BD_SET_DELAY    0x0003 /* payload: link, milliseconds (4 bytes big endian), 0 for light time */
#define CROSSLINK_BD_RESET        0x0004 /* clears overrides and frames in flight */

/* Port every simulator listens on for its neighbors, on the crosslink network. */
#ifndef CROSSLINK_CFG_PEER_PORT
#define CROSSLINK_CFG_PEER_PORT 5600
#endif
/* How long a simulator waits, in wall time, for a neighbor's position before it gives up on that neighbor. */
#ifndef CROSSLINK_SIM_PEER_WAIT_MS
#define CROSSLINK_SIM_PEER_WAIT_MS 3000
#endif
/* The shortest delivery time: one simulation tick, so a frame is never delivered in the tick it was sent. */
#ifndef CROSSLINK_SIM_TICK_NS
#define CROSSLINK_SIM_TICK_NS 10000000ULL
#endif

/* Defaults that keep the model compiling, and idle with no links, when the orchestrator has not rendered one. */
#ifndef CROSSLINK_CFG_VEHICLE_INDEX
#define CROSSLINK_CFG_VEHICLE_INDEX 0
#endif
#ifndef CROSSLINK_CFG_BODY_RADIUS_M
#define CROSSLINK_CFG_BODY_RADIUS_M 0.0
#endif
#ifndef CROSSLINK_CFG_NUM_LINKS
#define CROSSLINK_CFG_NUM_LINKS 0
#define CROSSLINK_CFG_LINKS { { 0 } }
#endif

/* Datagrams between neighboring simulators */
#define CROSSLINK_PEER_MAGIC       0x584C4E4BU /* "XLNK" */
#define CROSSLINK_PEER_VERSION     1U
#define CROSSLINK_PEER_STATE       1U /* tick time and position, once per tick */
#define CROSSLINK_PEER_FRAME       2U /* a frame in flight, with its delivery time */
#define CROSSLINK_PEER_HEADER_LEN  16U /* magic, version, type, source, destination, tick time */

typedef struct
{
    /* Peer */
    struct sockaddr_in peer_addr;
    double             peer_pos[3];
    uint64_t           peer_state_ns;   /* tick time of the newest position received */
    bool               peer_has_state;
    bool               peer_lost;       /* gave up waiting for it */

    /* Model of this simulator's direction of the link, and frames arriving from the peer */
    crosslink_model_t  model;
    crosslink_queue_t  rx_queue;
    bool               forced_outage;   /* set by a backdoor; the scripted outages are in the model */

    /* Link state at the current tick */
    crosslink_verdict_t verdict;
    bool                reported;
    crosslink_verdict_t reported_verdict;

    /* Counters */
    uint32_t tx_frames;
    uint32_t tx_refused;
    uint32_t tx_dropped;
    uint32_t rx_frames;
} crosslink_sim_link_t;

/*
 * Complete mutable state for one crosslink simulator instance.
 */
typedef struct
{
    transport_port_t uart_port;
    simulith_power_runtime_t power;

    int      udp_fd;
    double   own_pos[3];
    bool     own_valid;
    uint64_t now_ns;

    uint32_t             num_links;
    crosslink_sim_link_t links[CROSSLINK_DEVICE_MAX_LINKS];
} crosslink_sim_state_t;

#endif /* CROSSLINK_SIM_H */
