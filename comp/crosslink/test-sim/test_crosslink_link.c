/*
 * Unity tests for the crosslink link model (comp/crosslink/sim/crosslink_link.c): range, light time, occlusion by
 * the central body, scripted disruptions, loss, and the delivery queue.
 */
#include <math.h>
#include <string.h>

#include "unity.h"

#include "crosslink_link.h"

#define MOON_RADIUS_M 1737400.0
#define TICK_NS       10000000ULL
#define SECOND_NS     1000000000ULL

#define ASSERT_NEAR(expected, actual, tol) \
    TEST_ASSERT_TRUE_MESSAGE(fabs((expected) - (actual)) <= (tol), "value outside tolerance")

static crosslink_model_t g_model;

void setUp(void)
{
    memset(&g_model, 0, sizeof(g_model));
    g_model.min_delay_ns = TICK_NS;
    crosslink_model_seed(&g_model, 7U);
}

void tearDown(void) {}

/* Two vehicles above the same meridian, 2000 km apart, well clear of the Moon. */
static const double OWN[3] = {MOON_RADIUS_M + 500000.0, 0.0, 0.0};
static const double NEAR_PEER[3] = {MOON_RADIUS_M + 500000.0, 2000000.0, 0.0};

static void test_range_is_the_distance_between_positions(void)
{
    ASSERT_NEAR(2000000.0, crosslink_range_m(OWN, NEAR_PEER), 1e-6);
    ASSERT_NEAR(0.0, crosslink_range_m(OWN, OWN), 0.0);
}

static void test_delay_follows_the_speed_of_light_and_never_drops_below_one_tick(void)
{
    /* The Moon is about 384,400 km from Earth: 1.282 s one way. */
    uint64_t earth_moon = crosslink_range_delay_ns(384400000.0, TICK_NS);
    TEST_ASSERT_TRUE(earth_moon > 1281000000ULL && earth_moon < 1283000000ULL);
    TEST_ASSERT_EQUAL_UINT64(TICK_NS, crosslink_range_delay_ns(1000.0, TICK_NS));
    TEST_ASSERT_EQUAL_UINT64(0, crosslink_range_delay_ns(0.0, 0));
}

static void test_a_vehicle_on_the_far_side_of_the_body_is_occluded(void)
{
    const double far_side[3] = {-(MOON_RADIUS_M + 500000.0), 0.0, 0.0};
    TEST_ASSERT_FALSE(crosslink_line_of_sight(OWN, far_side, MOON_RADIUS_M));
    TEST_ASSERT_TRUE(crosslink_line_of_sight(OWN, NEAR_PEER, MOON_RADIUS_M));
}

static void test_a_line_that_grazes_just_outside_the_surface_is_clear(void)
{
    /* Both at x = 0, y = +/- 5000 km, z = surface + 1 m: the chord passes 1 m above the surface at its middle. */
    const double a[3] = {0.0, -5000000.0, MOON_RADIUS_M + 1.0};
    const double b[3] = {0.0, 5000000.0, MOON_RADIUS_M + 1.0};
    const double c[3] = {0.0, -5000000.0, MOON_RADIUS_M - 1.0};
    const double d[3] = {0.0, 5000000.0, MOON_RADIUS_M - 1.0};
    TEST_ASSERT_TRUE(crosslink_line_of_sight(a, b, MOON_RADIUS_M));
    TEST_ASSERT_FALSE(crosslink_line_of_sight(c, d, MOON_RADIUS_M));
}

static void test_the_closest_point_of_a_segment_is_clamped_to_its_ends(void)
{
    /* Both on the same side of the body, the line extended would pass through it but the segment does not. */
    const double a[3] = {3000000.0, 0.0, 0.0};
    const double b[3] = {2500000.0, 0.0, 0.0};
    TEST_ASSERT_TRUE(crosslink_line_of_sight(a, b, MOON_RADIUS_M));
    TEST_ASSERT_TRUE(crosslink_line_of_sight(a, a, MOON_RADIUS_M));
}

static void test_a_zero_body_radius_never_blocks(void)
{
    const double far_side[3] = {-(MOON_RADIUS_M + 500000.0), 0.0, 0.0};
    TEST_ASSERT_TRUE(crosslink_line_of_sight(OWN, far_side, 0.0));
}

static void test_a_frame_in_range_and_in_sight_is_admitted_with_the_light_time(void)
{
    g_model.max_range_m = 12000000.0;
    crosslink_decision_t decision = crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OK, decision.verdict);
    ASSERT_NEAR(2000000.0, decision.range_m, 1e-6);
    /* 2000 km is 6.7 ms of light time, so the one tick floor applies. */
    TEST_ASSERT_EQUAL_UINT64(TICK_NS, decision.delay_ns);

    const double distant[3] = {MOON_RADIUS_M + 500000.0, 12000000.0, 0.0};
    g_model.max_range_m = 0.0;
    decision = crosslink_model_admit(&g_model, OWN, distant, MOON_RADIUS_M, 0);
    TEST_ASSERT_EQUAL_UINT64(crosslink_range_delay_ns(12000000.0, 0), decision.delay_ns);
    TEST_ASSERT_TRUE(decision.delay_ns > TICK_NS);
}

static void test_a_fixed_delay_replaces_the_light_time(void)
{
    g_model.fixed_delay_ns = 250000000ULL;
    crosslink_decision_t decision = crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0);
    TEST_ASSERT_EQUAL_UINT64(250000000ULL, decision.delay_ns);
}

static void test_out_of_range_beats_every_other_cause_but_an_outage(void)
{
    g_model.max_range_m = 1000000.0;
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OUT_OF_RANGE,
                      crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0).verdict);
    const crosslink_disruption_t outage = {CROSSLINK_DISRUPT_OUTAGE, 0, SECOND_NS, 0, 0};
    TEST_ASSERT_TRUE(crosslink_model_add_disruption(&g_model, &outage));
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OUTAGE,
                      crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0).verdict);
}

static void test_an_occluded_frame_is_refused(void)
{
    const double far_side[3] = {-(MOON_RADIUS_M + 500000.0), 0.0, 0.0};
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OCCLUDED,
                      crosslink_model_admit(&g_model, OWN, far_side, MOON_RADIUS_M, 0).verdict);
}

static void test_an_outage_covers_exactly_its_window(void)
{
    const crosslink_disruption_t outage = {CROSSLINK_DISRUPT_OUTAGE, 300 * SECOND_NS, 420 * SECOND_NS, 0, 0};
    TEST_ASSERT_TRUE(crosslink_model_add_disruption(&g_model, &outage));
    TEST_ASSERT_FALSE(crosslink_model_in_outage(&g_model, 300 * SECOND_NS - 1));
    TEST_ASSERT_TRUE(crosslink_model_in_outage(&g_model, 300 * SECOND_NS));
    TEST_ASSERT_TRUE(crosslink_model_in_outage(&g_model, 420 * SECOND_NS - 1));
    TEST_ASSERT_FALSE(crosslink_model_in_outage(&g_model, 420 * SECOND_NS));
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OK, crosslink_model_state(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0));
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OUTAGE,
                      crosslink_model_state(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 350 * SECOND_NS));
}

static void test_a_delay_disruption_adds_to_the_delay_only_while_active(void)
{
    g_model.fixed_delay_ns = 100000000ULL;
    const crosslink_disruption_t slow = {CROSSLINK_DISRUPT_DELAY, SECOND_NS, 2 * SECOND_NS, 0, 400000000ULL};
    TEST_ASSERT_TRUE(crosslink_model_add_disruption(&g_model, &slow));
    TEST_ASSERT_EQUAL_UINT64(100000000ULL, crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0).delay_ns);
    TEST_ASSERT_EQUAL_UINT64(500000000ULL,
                             crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, SECOND_NS).delay_ns);
    TEST_ASSERT_EQUAL_UINT64(100000000ULL,
                             crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 2 * SECOND_NS).delay_ns);
}

static unsigned int count_drops(unsigned int frames, uint64_t now_ns)
{
    unsigned int dropped = 0;
    for (unsigned int i = 0; i < frames; i++)
    {
        if (crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, now_ns).verdict == CROSSLINK_ADMIT_DROPPED)
        {
            dropped++;
        }
    }
    return dropped;
}

static void test_loss_tracks_the_configured_rate(void)
{
    g_model.base_drop_ppm = 100000U; /* 10 percent */
    unsigned int dropped = count_drops(20000U, 0);
    TEST_ASSERT_TRUE_MESSAGE(dropped > 1800U && dropped < 2200U, "loss rate outside 10 +/- 1 percent");
}

static void test_a_drop_disruption_adds_loss_only_while_active(void)
{
    const crosslink_disruption_t lossy = {CROSSLINK_DISRUPT_DROP, SECOND_NS, 2 * SECOND_NS, 1000000U, 0};
    TEST_ASSERT_TRUE(crosslink_model_add_disruption(&g_model, &lossy));
    TEST_ASSERT_EQUAL_UINT(0, count_drops(100U, 0));
    TEST_ASSERT_EQUAL_UINT(100, count_drops(100U, SECOND_NS));
    TEST_ASSERT_EQUAL_UINT(0, count_drops(100U, 2 * SECOND_NS));
}

static void test_the_same_seed_gives_the_same_losses(void)
{
    crosslink_model_t first = g_model;
    crosslink_model_t second = g_model;
    first.base_drop_ppm = second.base_drop_ppm = 300000U;
    crosslink_model_seed(&first, 99U);
    crosslink_model_seed(&second, 99U);
    for (unsigned int i = 0; i < 500U; i++)
    {
        TEST_ASSERT_EQUAL(crosslink_model_admit(&first, OWN, NEAR_PEER, MOON_RADIUS_M, 0).verdict,
                          crosslink_model_admit(&second, OWN, NEAR_PEER, MOON_RADIUS_M, 0).verdict);
    }
}

static void test_a_down_link_does_not_consume_loss_draws(void)
{
    g_model.base_drop_ppm = 500000U;
    crosslink_model_t untouched = g_model;
    const crosslink_disruption_t outage = {CROSSLINK_DISRUPT_OUTAGE, 0, SECOND_NS, 0, 0};
    TEST_ASSERT_TRUE(crosslink_model_add_disruption(&g_model, &outage));
    for (unsigned int i = 0; i < 50U; i++)
    {
        (void)crosslink_model_admit(&g_model, OWN, NEAR_PEER, MOON_RADIUS_M, 0);
    }
    TEST_ASSERT_EQUAL_UINT32(untouched.prng, g_model.prng);
}

static void test_a_zero_seed_does_not_lock_up_the_generator(void)
{
    crosslink_model_seed(&g_model, 0U);
    g_model.base_drop_ppm = 500000U;
    unsigned int dropped = count_drops(2000U, 0);
    TEST_ASSERT_TRUE(dropped > 0U && dropped < 2000U);
}

static void test_a_full_or_empty_window_is_not_a_disruption(void)
{
    const crosslink_disruption_t empty = {CROSSLINK_DISRUPT_OUTAGE, SECOND_NS, SECOND_NS, 0, 0};
    const crosslink_disruption_t unknown = {9, 0, SECOND_NS, 0, 0};
    const crosslink_disruption_t good = {CROSSLINK_DISRUPT_OUTAGE, 0, SECOND_NS, 0, 0};
    TEST_ASSERT_FALSE(crosslink_model_add_disruption(&g_model, &empty));
    TEST_ASSERT_FALSE(crosslink_model_add_disruption(&g_model, &unknown));
    for (unsigned int i = 0; i < CROSSLINK_MAX_DISRUPTIONS; i++)
    {
        TEST_ASSERT_TRUE(crosslink_model_add_disruption(&g_model, &good));
    }
    TEST_ASSERT_FALSE(crosslink_model_add_disruption(&g_model, &good));
}

/* ---- delivery queue ------------------------------------------------------------------------------------------- */

static crosslink_queue_t g_queue;

static void test_the_queue_releases_frames_in_delivery_order_when_due(void)
{
    memset(&g_queue, 0, sizeof(g_queue));
    const uint8_t late[] = {2}, early[] = {1}, same_a[] = {3}, same_b[] = {4};
    TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, 500, late, 1));
    TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, 100, early, 1));
    TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, 500, same_a, 1));
    TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, 500, same_b, 1));

    TEST_ASSERT_NULL(crosslink_queue_peek_due(&g_queue, 99));
    const crosslink_frame_t *frame = crosslink_queue_peek_due(&g_queue, 100);
    TEST_ASSERT_NOT_NULL(frame);
    TEST_ASSERT_EQUAL_UINT8(1, frame->data[0]);
    crosslink_queue_pop(&g_queue);
    TEST_ASSERT_NULL(crosslink_queue_peek_due(&g_queue, 499));

    /* Equal delivery times come out in arrival order. */
    uint8_t order[3];
    for (unsigned int i = 0; i < 3U; i++)
    {
        frame = crosslink_queue_peek_due(&g_queue, 500);
        TEST_ASSERT_NOT_NULL(frame);
        order[i] = frame->data[0];
        crosslink_queue_pop(&g_queue);
    }
    TEST_ASSERT_EQUAL_UINT8(2, order[0]);
    TEST_ASSERT_EQUAL_UINT8(3, order[1]);
    TEST_ASSERT_EQUAL_UINT8(4, order[2]);
    TEST_ASSERT_NULL(crosslink_queue_peek_due(&g_queue, 1000));
}

static void test_the_queue_counts_overflow_and_refuses_long_frames(void)
{
    memset(&g_queue, 0, sizeof(g_queue));
    static const uint8_t one[1] = {0};
    static uint8_t huge[CROSSLINK_MAX_FRAME + 1U];
    for (unsigned int i = 0; i < CROSSLINK_QUEUE_DEPTH; i++)
    {
        TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, i, one, 1));
    }
    TEST_ASSERT_FALSE(crosslink_queue_push(&g_queue, 0, one, 1));
    TEST_ASSERT_EQUAL_UINT32(1, g_queue.overflowed);
    crosslink_queue_clear(&g_queue);
    TEST_ASSERT_FALSE(crosslink_queue_push(&g_queue, 0, huge, sizeof(huge)));
    TEST_ASSERT_EQUAL_UINT32(2, g_queue.overflowed);
    TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, 0, huge, CROSSLINK_MAX_FRAME));
}

static void test_the_queue_accepts_empty_frames_and_pops_safely_when_empty(void)
{
    memset(&g_queue, 0, sizeof(g_queue));
    crosslink_queue_pop(&g_queue);
    TEST_ASSERT_EQUAL_UINT32(0, g_queue.count);
    TEST_ASSERT_TRUE(crosslink_queue_push(&g_queue, 0, NULL, 0));
    const crosslink_frame_t *frame = crosslink_queue_peek_due(&g_queue, 0);
    TEST_ASSERT_NOT_NULL(frame);
    TEST_ASSERT_EQUAL_UINT32(0, frame->len);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_range_is_the_distance_between_positions);
    RUN_TEST(test_delay_follows_the_speed_of_light_and_never_drops_below_one_tick);
    RUN_TEST(test_a_vehicle_on_the_far_side_of_the_body_is_occluded);
    RUN_TEST(test_a_line_that_grazes_just_outside_the_surface_is_clear);
    RUN_TEST(test_the_closest_point_of_a_segment_is_clamped_to_its_ends);
    RUN_TEST(test_a_zero_body_radius_never_blocks);
    RUN_TEST(test_a_frame_in_range_and_in_sight_is_admitted_with_the_light_time);
    RUN_TEST(test_a_fixed_delay_replaces_the_light_time);
    RUN_TEST(test_out_of_range_beats_every_other_cause_but_an_outage);
    RUN_TEST(test_an_occluded_frame_is_refused);
    RUN_TEST(test_an_outage_covers_exactly_its_window);
    RUN_TEST(test_a_delay_disruption_adds_to_the_delay_only_while_active);
    RUN_TEST(test_loss_tracks_the_configured_rate);
    RUN_TEST(test_a_drop_disruption_adds_loss_only_while_active);
    RUN_TEST(test_the_same_seed_gives_the_same_losses);
    RUN_TEST(test_a_down_link_does_not_consume_loss_draws);
    RUN_TEST(test_a_zero_seed_does_not_lock_up_the_generator);
    RUN_TEST(test_a_full_or_empty_window_is_not_a_disruption);
    RUN_TEST(test_the_queue_releases_frames_in_delivery_order_when_due);
    RUN_TEST(test_the_queue_counts_overflow_and_refuses_long_frames);
    RUN_TEST(test_the_queue_accepts_empty_frames_and_pops_safely_when_empty);
    return UNITY_END();
}
