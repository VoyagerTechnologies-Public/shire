#ifndef CROSSLINK_LINK_H
#define CROSSLINK_LINK_H

/*
** Link model for the crosslink simulator: line of sight past the central body, range, light time delay, scripted
** disruptions, and random loss. Pure logic with no sockets, threads or clocks, so it can be unit tested alone and
** gives the same answer for the same inputs. The simulator calls it once per frame with both vehicles' inertial
** positions at the same simulated time.
*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CROSSLINK_SPEED_OF_LIGHT_MPS 299792458.0
#define CROSSLINK_PPM_SCALE          1000000U
#define CROSSLINK_MAX_DISRUPTIONS    8U
/* The largest frame the delivery queue holds (an encapsulated bundle). */
#define CROSSLINK_MAX_FRAME          2048U

typedef enum
{
    CROSSLINK_DISRUPT_OUTAGE = 0, /* the link carries nothing */
    CROSSLINK_DISRUPT_DROP   = 1, /* extra loss, in parts per million */
    CROSSLINK_DISRUPT_DELAY  = 2  /* extra one way delay */
} crosslink_disruption_type_t;

/* One scripted disruption, active while start_ns <= now < end_ns. */
typedef struct
{
    uint8_t  type;
    uint64_t start_ns;
    uint64_t end_ns;
    uint32_t drop_ppm;
    uint64_t delay_ns;
} crosslink_disruption_t;

/* One direction of one link: the settings and the loss generator it owns. */
typedef struct
{
    double   max_range_m;       /* 0 means no limit */
    uint64_t fixed_delay_ns;    /* 0 means range divided by the speed of light */
    uint64_t min_delay_ns;      /* delivery is never sooner than this (one tick) */
    uint32_t base_drop_ppm;
    uint32_t prng;
    uint32_t num_disruptions;
    crosslink_disruption_t disruptions[CROSSLINK_MAX_DISRUPTIONS];
} crosslink_model_t;

typedef enum
{
    CROSSLINK_ADMIT_OK = 0,
    CROSSLINK_ADMIT_OUT_OF_RANGE,
    CROSSLINK_ADMIT_OCCLUDED,
    CROSSLINK_ADMIT_OUTAGE,
    CROSSLINK_ADMIT_DROPPED
} crosslink_verdict_t;

typedef struct
{
    crosslink_verdict_t verdict;
    uint64_t            delay_ns; /* valid for CROSSLINK_ADMIT_OK */
    double              range_m;
} crosslink_decision_t;

/* Distance between two inertial positions [m]. */
double crosslink_range_m(const double a[3], const double b[3]);

/* True when the straight line between a and b stays outside a sphere of radius body_radius_m centered on the origin
 * of the inertial frame (42 centers it on the orbited body). A body radius of zero never blocks. */
bool crosslink_line_of_sight(const double a[3], const double b[3], double body_radius_m);

/* One way delay [ns] for a range, never below min_delay_ns. */
uint64_t crosslink_range_delay_ns(double range_m, uint64_t min_delay_ns);

/* Seeds the loss generator (a zero seed is mapped to a nonzero state). */
void crosslink_model_seed(crosslink_model_t *model, uint32_t seed);

/* Adds a disruption. False if the model is full, the window is empty, or the type is unknown. */
bool crosslink_model_add_disruption(crosslink_model_t *model, const crosslink_disruption_t *disruption);

/* True while an outage is scripted at now_ns. */
bool crosslink_model_in_outage(const crosslink_model_t *model, uint64_t now_ns);

/* Whether the link could carry a frame at now_ns, ignoring random loss and without consuming the generator. */
crosslink_verdict_t crosslink_model_state(const crosslink_model_t *model, const double own[3], const double peer[3],
                                          double body_radius_m, uint64_t now_ns);

/* Decides what happens to one frame sent at now_ns. Consumes one loss draw only when the link is otherwise up, so a
 * down link never disturbs the sequence of draws. */
crosslink_decision_t crosslink_model_admit(crosslink_model_t *model, const double own[3], const double peer[3],
                                           double body_radius_m, uint64_t now_ns);

/* ---- Frames in flight, held until their delivery time --------------------------------------------------------- */

#ifndef CROSSLINK_QUEUE_DEPTH
#define CROSSLINK_QUEUE_DEPTH 64U
#endif

typedef struct
{
    uint64_t deliver_ns;
    uint32_t len;
    uint8_t  data[CROSSLINK_MAX_FRAME];
} crosslink_frame_t;

typedef struct
{
    crosslink_frame_t items[CROSSLINK_QUEUE_DEPTH];
    uint32_t          count;
    uint32_t          overflowed;
} crosslink_queue_t;

/* Inserts a frame in delivery time order. False (and counted) if the queue is full or the frame is too long. */
bool crosslink_queue_push(crosslink_queue_t *queue, uint64_t deliver_ns, const uint8_t *data, uint32_t len);

/* The earliest frame if it is due at now_ns, else NULL. */
const crosslink_frame_t *crosslink_queue_peek_due(const crosslink_queue_t *queue, uint64_t now_ns);

/* Discards the earliest frame. */
void crosslink_queue_pop(crosslink_queue_t *queue);

/* Discards everything in flight. */
void crosslink_queue_clear(crosslink_queue_t *queue);

#endif /* CROSSLINK_LINK_H */
