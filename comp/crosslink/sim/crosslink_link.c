#include "crosslink_link.h"

#include <math.h>
#include <string.h>

double crosslink_range_m(const double a[3], const double b[3])
{
    double dx = b[0] - a[0];
    double dy = b[1] - a[1];
    double dz = b[2] - a[2];

    return sqrt(dx * dx + dy * dy + dz * dz);
}

bool crosslink_line_of_sight(const double a[3], const double b[3], double body_radius_m)
{
    double d[3];
    double length_sq;
    double t;
    double closest[3];

    if (body_radius_m <= 0.0)
    {
        return true;
    }

    d[0] = b[0] - a[0];
    d[1] = b[1] - a[1];
    d[2] = b[2] - a[2];
    length_sq = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];

    /* Closest point of the segment to the body's center, which is the frame origin. */
    t = (length_sq > 0.0) ? -(a[0] * d[0] + a[1] * d[1] + a[2] * d[2]) / length_sq : 0.0;
    if (t < 0.0)
    {
        t = 0.0;
    }
    else if (t > 1.0)
    {
        t = 1.0;
    }
    closest[0] = a[0] + t * d[0];
    closest[1] = a[1] + t * d[1];
    closest[2] = a[2] + t * d[2];

    return (closest[0] * closest[0] + closest[1] * closest[1] + closest[2] * closest[2]) >=
           body_radius_m * body_radius_m;
}

uint64_t crosslink_range_delay_ns(double range_m, uint64_t min_delay_ns)
{
    uint64_t delay = (uint64_t)llround(range_m / CROSSLINK_SPEED_OF_LIGHT_MPS * 1.0e9);

    return (delay < min_delay_ns) ? min_delay_ns : delay;
}

static uint32_t crosslink_prng_next(crosslink_model_t *model)
{
    uint32_t value = model->prng;

    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    model->prng = value;
    return value;
}

void crosslink_model_seed(crosslink_model_t *model, uint32_t seed)
{
    model->prng = (seed != 0U) ? seed : 0x9E3779B9U;
}

bool crosslink_model_add_disruption(crosslink_model_t *model, const crosslink_disruption_t *disruption)
{
    if (model->num_disruptions >= CROSSLINK_MAX_DISRUPTIONS || disruption->end_ns <= disruption->start_ns ||
        disruption->type > CROSSLINK_DISRUPT_DELAY)
    {
        return false;
    }
    model->disruptions[model->num_disruptions++] = *disruption;
    return true;
}

static bool crosslink_active(const crosslink_disruption_t *disruption, uint64_t now_ns)
{
    return now_ns >= disruption->start_ns && now_ns < disruption->end_ns;
}

bool crosslink_model_in_outage(const crosslink_model_t *model, uint64_t now_ns)
{
    for (uint32_t i = 0; i < model->num_disruptions; i++)
    {
        if (model->disruptions[i].type == CROSSLINK_DISRUPT_OUTAGE && crosslink_active(&model->disruptions[i], now_ns))
        {
            return true;
        }
    }
    return false;
}

crosslink_verdict_t crosslink_model_state(const crosslink_model_t *model, const double own[3], const double peer[3],
                                          double body_radius_m, uint64_t now_ns)
{
    if (crosslink_model_in_outage(model, now_ns))
    {
        return CROSSLINK_ADMIT_OUTAGE;
    }
    if (model->max_range_m > 0.0 && crosslink_range_m(own, peer) > model->max_range_m)
    {
        return CROSSLINK_ADMIT_OUT_OF_RANGE;
    }
    if (!crosslink_line_of_sight(own, peer, body_radius_m))
    {
        return CROSSLINK_ADMIT_OCCLUDED;
    }
    return CROSSLINK_ADMIT_OK;
}

crosslink_decision_t crosslink_model_admit(crosslink_model_t *model, const double own[3], const double peer[3],
                                           double body_radius_m, uint64_t now_ns)
{
    crosslink_decision_t decision;
    uint64_t extra_delay_ns = 0;
    uint64_t drop_ppm = model->base_drop_ppm;

    decision.range_m = crosslink_range_m(own, peer);
    decision.delay_ns = 0;
    decision.verdict = crosslink_model_state(model, own, peer, body_radius_m, now_ns);
    if (decision.verdict != CROSSLINK_ADMIT_OK)
    {
        return decision;
    }

    for (uint32_t i = 0; i < model->num_disruptions; i++)
    {
        if (!crosslink_active(&model->disruptions[i], now_ns))
        {
            continue;
        }
        if (model->disruptions[i].type == CROSSLINK_DISRUPT_DROP)
        {
            drop_ppm += model->disruptions[i].drop_ppm;
        }
        else if (model->disruptions[i].type == CROSSLINK_DISRUPT_DELAY)
        {
            extra_delay_ns += model->disruptions[i].delay_ns;
        }
    }

    if (drop_ppm > CROSSLINK_PPM_SCALE)
    {
        drop_ppm = CROSSLINK_PPM_SCALE;
    }
    if (drop_ppm > 0U && (crosslink_prng_next(model) % CROSSLINK_PPM_SCALE) < drop_ppm)
    {
        decision.verdict = CROSSLINK_ADMIT_DROPPED;
        return decision;
    }

    decision.delay_ns = ((model->fixed_delay_ns > 0U) ? model->fixed_delay_ns
                                                      : crosslink_range_delay_ns(decision.range_m, 0U)) +
                        extra_delay_ns;
    if (decision.delay_ns < model->min_delay_ns)
    {
        decision.delay_ns = model->min_delay_ns;
    }
    return decision;
}

bool crosslink_queue_push(crosslink_queue_t *queue, uint64_t deliver_ns, const uint8_t *data, uint32_t len)
{
    uint32_t position;

    if (len > CROSSLINK_MAX_FRAME || queue->count >= CROSSLINK_QUEUE_DEPTH)
    {
        queue->overflowed++;
        return false;
    }

    /* After every frame that is due no later than this one, so equal delivery times stay in arrival order. */
    position = queue->count;
    while (position > 0U && queue->items[position - 1U].deliver_ns > deliver_ns)
    {
        position--;
    }
    memmove(&queue->items[position + 1U], &queue->items[position],
            (size_t)(queue->count - position) * sizeof(queue->items[0]));
    queue->items[position].deliver_ns = deliver_ns;
    queue->items[position].len = len;
    if (len > 0U)
    {
        memcpy(queue->items[position].data, data, len);
    }
    queue->count++;
    return true;
}

const crosslink_frame_t *crosslink_queue_peek_due(const crosslink_queue_t *queue, uint64_t now_ns)
{
    if (queue->count == 0U || queue->items[0].deliver_ns > now_ns)
    {
        return NULL;
    }
    return &queue->items[0];
}

void crosslink_queue_pop(crosslink_queue_t *queue)
{
    if (queue->count == 0U)
    {
        return;
    }
    queue->count--;
    memmove(&queue->items[0], &queue->items[1], (size_t)queue->count * sizeof(queue->items[0]));
}

void crosslink_queue_clear(crosslink_queue_t *queue)
{
    queue->count = 0U;
}
