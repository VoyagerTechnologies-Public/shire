/*
 * Unity tests for the crosslink component simulator (comp/crosslink/sim/crosslink_sim.c).
 *
 * The simulator is compiled into this test with a fixed configuration (crosslink_test_cfg.h): one link to
 * neighbor 1, which the tests play over UDP, with an outage from 100 s to 200 s. The flight software side is the
 * simulated UART, driven by a client thread like a real exchange.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include "unity.h"

#include "crosslink_sim.c"

#define TICK_NS   10000000ULL
#define SECOND_NS 1000000000ULL
#define MOON_R    1738000.0

static const component_interface_t *g_iface;
static component_state_t           *g_state;
static int                          g_peer_fd = -1;
static simulith_42_context_t        g_context;

/* The neighbor, as the tests see it. */
static double g_peer_pos[3] = {MOON_R + 500000.0, 2000000.0, 0.0};

/* ---- The neighbor's side -------------------------------------------------------------------------------------- */

static int open_peer(void)
{
    struct sockaddr_in addr;
    int enable = 1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(CROSSLINK_CFG_PEER_PORT);
    inet_pton(AF_INET, "127.0.0.2", &addr.sin_addr);
    TEST_ASSERT_EQUAL_INT(0, bind(fd, (struct sockaddr *)&addr, sizeof(addr)));
    return fd;
}

static void send_to_sim(const uint8_t *data, size_t length)
{
    struct sockaddr_in addr;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(CROSSLINK_CFG_PEER_PORT);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    TEST_ASSERT_EQUAL_INT((int)length, (int)sendto(g_peer_fd, data, length, 0, (struct sockaddr *)&addr, sizeof(addr)));
}

/* A datagram from neighbor 1 to this vehicle (index 0). */
static size_t peer_datagram(uint8_t *out, uint8_t type, uint64_t tick_ns, uint8_t source, uint8_t destination)
{
    crosslink_put_u32(out, CROSSLINK_PEER_MAGIC);
    out[4] = (uint8_t)CROSSLINK_PEER_VERSION;
    out[5] = type;
    out[6] = source;
    out[7] = destination;
    crosslink_put_u64(out + 8, tick_ns);
    return CROSSLINK_PEER_HEADER_LEN;
}

static void send_peer_state(uint64_t tick_ns)
{
    uint8_t datagram[CROSSLINK_PEER_HEADER_LEN + 3U * sizeof(double)];
    size_t length = peer_datagram(datagram, CROSSLINK_PEER_STATE, tick_ns, 1, 0);

    memcpy(datagram + length, g_peer_pos, sizeof(g_peer_pos));
    send_to_sim(datagram, length + sizeof(g_peer_pos));
}

static void send_peer_frame(uint64_t tick_ns, uint64_t deliver_ns, const uint8_t *payload, uint32_t length)
{
    uint8_t datagram[CROSSLINK_PEER_HEADER_LEN + 12U + 64U];
    size_t header = peer_datagram(datagram, CROSSLINK_PEER_FRAME, tick_ns, 1, 0);

    crosslink_put_u64(datagram + header, deliver_ns);
    crosslink_put_u32(datagram + header + 8U, length);
    memcpy(datagram + header + 12U, payload, length);
    send_to_sim(datagram, header + 12U + length);
}

/* Reads the next datagram the simulator sent to the neighbor, waiting a little. Returns its length or 0. */
static size_t read_from_sim(uint8_t *out, size_t capacity)
{
    struct pollfd item = {g_peer_fd, POLLIN, 0};

    if (poll(&item, 1, 200) <= 0)
    {
        return 0;
    }
    ssize_t received = recv(g_peer_fd, out, capacity, 0);
    return received > 0 ? (size_t)received : 0;
}

/* True when nothing more arrives within a short time. */
static bool nothing_from_sim(void)
{
    uint8_t scratch[256];
    struct pollfd item = {g_peer_fd, POLLIN, 0};

    if (poll(&item, 1, 50) <= 0)
    {
        return true;
    }
    return recv(g_peer_fd, scratch, sizeof(scratch), 0) <= 0;
}

/* ---- The flight software's side ------------------------------------------------------------------------------- */

typedef struct
{
    uint8_t request[CROSSLINK_DEVICE_MAX_FRAME];
    size_t  request_length;
    uint8_t response[SIMULITH_TRANSPORT_BUFFER_SIZE];
    int     request_status;
    int     response_bytes;
    volatile int finished;
} exchange_t;

static void *run_exchange(void *argument)
{
    exchange_t *exchange = argument;
    transport_port_t client;

    memset(&client, 0, sizeof(client));
    snprintf(client.name, sizeof(client.name), "crosslink_test_client");
    snprintf(client.address, sizeof(client.address), "ipc:///tmp/simulith_pub:%d", SIMULITH_UART_BASE_PORT + CROSSLINK_CFG_HANDLE);
    client.is_server = 0;
    if (simulith_transport_init(&client) == SIMULITH_TRANSPORT_SUCCESS)
    {
        exchange->request_status = simulith_transport_request(&client, exchange->request, exchange->request_length, 1000);
        exchange->response_bytes = simulith_transport_receive(&client, exchange->response, sizeof(exchange->response));
        simulith_transport_close(&client);
    }
    exchange->finished = 1;
    return NULL;
}

/* Sends a request on the UART and services it, as the director does during EXECUTE. */
static void do_exchange(exchange_t *exchange, uint64_t now_ns)
{
    pthread_t thread;

    exchange->finished = 0;
    exchange->request_status = -1;
    exchange->response_bytes = 0;
    pthread_create(&thread, NULL, run_exchange, exchange);
    for (int attempts = 0; !exchange->finished && attempts < 2000; attempts++)
    {
        TEST_ASSERT_NOT_EQUAL(COMPONENT_ERROR, g_iface->service(g_state, now_ns, &g_context));
        usleep(1000);
    }
    pthread_join(thread, NULL);
}

static void exchange_frame(exchange_t *exchange, uint8_t link, const uint8_t *payload, uint16_t length, uint64_t now_ns)
{
    exchange->request_length = CROSSLINK_EncodeFrame(CROSSLINK_DEVICE_EXCHANGE_CMD, link, 0, payload, length,
                                                     exchange->request, sizeof(exchange->request));
    TEST_ASSERT_TRUE(exchange->request_length > 0);
    do_exchange(exchange, now_ns);
}

static void decode_response(const exchange_t *exchange, crosslink_device_frame_t *frame)
{
    TEST_ASSERT_EQUAL_INT(0, CROSSLINK_DecodeFrame(exchange->response, (size_t)exchange->response_bytes, frame));
}

/* ---- Tick helper ---------------------------------------------------------------------------------------------- */

/* Runs PREPARE for one tick: the neighbor sends its position first, as it would during its own PREPARE. */
static void tick(uint64_t now_ns)
{
    send_peer_state(now_ns);
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->on_tick(g_state, now_ns, &g_context));
}

static crosslink_sim_state_t *sim(void)
{
    return (crosslink_sim_state_t *)g_state;
}

void setUp(void)
{
    g_peer_pos[0] = MOON_R + 500000.0;
    g_peer_pos[1] = 2000000.0;
    g_peer_pos[2] = 0.0;
    memset(&g_context, 0, sizeof(g_context));
    g_context.valid = 1;
    g_context.pos_n[0] = MOON_R + 500000.0;
    g_iface = get_component_interface();
    g_peer_fd = open_peer();
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->create(&g_state));
}

void tearDown(void)
{
    g_iface->destroy(g_state);
    g_state = NULL;
    close(g_peer_fd);
}

/* ---- Tests ---------------------------------------------------------------------------------------------------- */

static void test_the_interface_describes_a_unique_component_with_service_callbacks(void)
{
    TEST_ASSERT_EQUAL_UINT32(SIMULITH_COMPONENT_API_VERSION, g_iface->api_version);
    TEST_ASSERT_EQUAL_STRING("crosslink_sim", g_iface->name);
    TEST_ASSERT_NOT_NULL(g_iface->on_tick);
    TEST_ASSERT_NOT_NULL(g_iface->service);
    TEST_ASSERT_NOT_NULL(g_iface->wait_for_service);
    TEST_ASSERT_EQUAL_PTR(g_iface, get_crosslink_sim_component_interface());
    TEST_ASSERT_EQUAL_UINT32(1, sim()->num_links);
    TEST_ASSERT_TRUE(sim()->udp_fd >= 0);
}

static void test_a_tick_sends_the_position_and_uses_the_neighbors_for_the_same_tick(void)
{
    uint8_t datagram[128];

    tick(0);
    size_t length = read_from_sim(datagram, sizeof(datagram));
    TEST_ASSERT_EQUAL_UINT32(CROSSLINK_PEER_HEADER_LEN + 3U * sizeof(double), length);
    TEST_ASSERT_EQUAL_UINT32(CROSSLINK_PEER_MAGIC, crosslink_get_u32(datagram));
    TEST_ASSERT_EQUAL_UINT8(CROSSLINK_PEER_STATE, datagram[5]);
    TEST_ASSERT_EQUAL_UINT8(0, datagram[6]);
    TEST_ASSERT_EQUAL_UINT8(1, datagram[7]);
    double position[3];
    memcpy(position, datagram + CROSSLINK_PEER_HEADER_LEN, sizeof(position));
    TEST_ASSERT_TRUE(position[0] == g_context.pos_n[0]);

    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OK, sim()->links[0].verdict);
    TEST_ASSERT_TRUE(sim()->links[0].peer_has_state);
    TEST_ASSERT_EQUAL_UINT64(0, sim()->links[0].peer_state_ns);
}

static void test_a_neighbor_that_stays_silent_is_given_up_on_once(void)
{
    uint8_t datagram[128];

    /* No position from the neighbor: the wait ends and the link counts as down. */
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->on_tick(g_state, 0, &g_context));
    TEST_ASSERT_TRUE(sim()->links[0].peer_lost);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OUTAGE, sim()->links[0].verdict);

    /* It is not waited for again, and its return brings the link back. */
    (void)read_from_sim(datagram, sizeof(datagram));
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->on_tick(g_state, TICK_NS, &g_context));
    TEST_ASSERT_TRUE(nothing_from_sim());
    tick(2 * TICK_NS);
    TEST_ASSERT_FALSE(sim()->links[0].peer_lost);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OK, sim()->links[0].verdict);
}

static void test_a_frame_from_the_flight_software_goes_to_the_neighbor_with_its_delivery_time(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    uint8_t datagram[256];
    const uint8_t payload[] = {1, 2, 3, 4, 5};

    tick(SECOND_NS);
    (void)read_from_sim(datagram, sizeof(datagram)); /* the position */
    exchange_frame(exchange, 0, payload, sizeof(payload), SECOND_NS);
    TEST_ASSERT_EQUAL_INT((int)exchange->request_length, exchange->request_status);

    size_t length = read_from_sim(datagram, sizeof(datagram));
    TEST_ASSERT_EQUAL_UINT32(CROSSLINK_PEER_HEADER_LEN + 12U + sizeof(payload), length);
    TEST_ASSERT_EQUAL_UINT8(CROSSLINK_PEER_FRAME, datagram[5]);
    /* 2000 km is 6.7 ms of light time, below the one tick floor. */
    TEST_ASSERT_EQUAL_UINT64(SECOND_NS + TICK_NS, crosslink_get_u64(datagram + CROSSLINK_PEER_HEADER_LEN));
    TEST_ASSERT_EQUAL_UINT32(sizeof(payload), crosslink_get_u32(datagram + CROSSLINK_PEER_HEADER_LEN + 8U));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, datagram + CROSSLINK_PEER_HEADER_LEN + 12U, sizeof(payload));
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].tx_frames);

    /* Nothing was due for the flight software, and the response says the link is up. */
    crosslink_device_frame_t frame;
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT8(CROSSLINK_DEVICE_NO_LINK, frame.link);
    TEST_ASSERT_EQUAL_UINT8(1, frame.up_mask);
    TEST_ASSERT_EQUAL_UINT16(0, frame.length);
    free(exchange);
}

static void test_a_farther_neighbor_delays_the_frame_by_the_light_time(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    uint8_t datagram[256];
    const uint8_t payload[] = {9};

    g_peer_pos[1] = 9000000.0; /* 9000 km: 30 ms */
    tick(SECOND_NS);
    (void)read_from_sim(datagram, sizeof(datagram));
    exchange_frame(exchange, 0, payload, sizeof(payload), SECOND_NS);
    (void)read_from_sim(datagram, sizeof(datagram));
    uint64_t deliver = crosslink_get_u64(datagram + CROSSLINK_PEER_HEADER_LEN);
    TEST_ASSERT_TRUE(deliver > SECOND_NS + 29000000ULL && deliver < SECOND_NS + 31000000ULL);
    free(exchange);
}

static void test_a_frame_from_the_neighbor_waits_until_it_is_due(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    const uint8_t payload[] = {0xAA, 0xBB, 0xCC};
    crosslink_device_frame_t frame;

    send_peer_frame(0, 3 * TICK_NS, payload, sizeof(payload));
    tick(TICK_NS);
    exchange_frame(exchange, CROSSLINK_DEVICE_NO_LINK, NULL, 0, TICK_NS);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT16(0, frame.length); /* not yet */

    tick(2 * TICK_NS);
    exchange_frame(exchange, CROSSLINK_DEVICE_NO_LINK, NULL, 0, 2 * TICK_NS);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT16(0, frame.length);

    tick(3 * TICK_NS);
    exchange_frame(exchange, CROSSLINK_DEVICE_NO_LINK, NULL, 0, 3 * TICK_NS);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT8(0, frame.link);
    TEST_ASSERT_EQUAL_UINT16(sizeof(payload), frame.length);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, frame.payload, sizeof(payload));
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].rx_frames);

    /* It is delivered once. */
    exchange_frame(exchange, CROSSLINK_DEVICE_NO_LINK, NULL, 0, 3 * TICK_NS);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT16(0, frame.length);
    free(exchange);
}

static void test_each_exchange_returns_one_frame_in_delivery_order(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    const uint8_t late[] = {2}, early[] = {1};
    crosslink_device_frame_t frame;

    send_peer_frame(0, 2 * TICK_NS, late, 1);
    send_peer_frame(0, TICK_NS, early, 1);
    tick(TICK_NS);
    tick(2 * TICK_NS);
    for (uint8_t expected = 1; expected <= 2; expected++)
    {
        exchange_frame(exchange, CROSSLINK_DEVICE_NO_LINK, NULL, 0, 2 * TICK_NS);
        decode_response(exchange, &frame);
        TEST_ASSERT_EQUAL_UINT16(1, frame.length);
        TEST_ASSERT_EQUAL_UINT8(expected, frame.payload[0]);
    }
    free(exchange);
}

static void test_during_the_outage_frames_are_refused_and_the_link_reports_down(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    uint8_t datagram[256];
    crosslink_device_frame_t frame;
    const uint8_t payload[] = {7};

    tick(150 * SECOND_NS);
    (void)read_from_sim(datagram, sizeof(datagram));
    exchange_frame(exchange, 0, payload, sizeof(payload), 150 * SECOND_NS);
    TEST_ASSERT_TRUE(nothing_from_sim());
    TEST_ASSERT_EQUAL_UINT32(0, sim()->links[0].tx_frames);
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].tx_refused);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT8(0, frame.up_mask);

    /* The window ends exactly at 200 s. */
    tick(200 * SECOND_NS);
    (void)read_from_sim(datagram, sizeof(datagram));
    exchange_frame(exchange, 0, payload, sizeof(payload), 200 * SECOND_NS);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT8(1, frame.up_mask);
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].tx_frames);
    free(exchange);
}

static void test_a_neighbor_behind_the_body_is_occluded(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    crosslink_device_frame_t frame;
    const uint8_t payload[] = {7};

    g_peer_pos[0] = -(MOON_R + 500000.0);
    g_peer_pos[1] = 0.0;
    tick(SECOND_NS);
    exchange_frame(exchange, 0, payload, sizeof(payload), SECOND_NS);
    decode_response(exchange, &frame);
    TEST_ASSERT_EQUAL_UINT8(0, frame.up_mask);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OCCLUDED, sim()->links[0].verdict);
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].tx_refused);
    free(exchange);
}

static void test_a_neighbor_beyond_the_range_limit_is_out_of_range(void)
{
    g_peer_pos[1] = 13000000.0;
    tick(SECOND_NS);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OUT_OF_RANGE, sim()->links[0].verdict);
}

static void test_a_transmit_to_an_unknown_link_is_ignored(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    const uint8_t payload[] = {7};

    tick(SECOND_NS);
    exchange_frame(exchange, 5, payload, sizeof(payload), SECOND_NS);
    TEST_ASSERT_EQUAL_INT((int)exchange->request_length, exchange->request_status);
    TEST_ASSERT_EQUAL_UINT32(0, sim()->links[0].tx_frames);
    free(exchange);
}

static void test_backdoors_force_an_outage_set_loss_and_delay_and_reset(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));
    uint8_t datagram[256];
    const uint8_t payload[] = {7};
    const uint8_t outage_on[] = {CROSSLINK_DEVICE_NO_LINK, 1}, outage_off[] = {0, 0};
    const uint8_t drop_all[] = {0, 0x00, 0x0F, 0x42, 0x40};   /* 1,000,000 ppm */
    const uint8_t delay_250[] = {0, 0x00, 0x00, 0x00, 0xFA};  /* 250 ms */

    g_iface->backdoor(g_state, CROSSLINK_BD_FORCE_OUTAGE, outage_on, sizeof(outage_on));
    tick(SECOND_NS);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OUTAGE, sim()->links[0].verdict);
    g_iface->backdoor(g_state, CROSSLINK_BD_FORCE_OUTAGE, outage_off, sizeof(outage_off));
    tick(2 * SECOND_NS);
    TEST_ASSERT_EQUAL(CROSSLINK_ADMIT_OK, sim()->links[0].verdict);

    g_iface->backdoor(g_state, CROSSLINK_BD_SET_DROP, drop_all, sizeof(drop_all));
    (void)read_from_sim(datagram, sizeof(datagram));
    (void)read_from_sim(datagram, sizeof(datagram));
    exchange_frame(exchange, 0, payload, sizeof(payload), 2 * SECOND_NS);
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].tx_dropped);
    TEST_ASSERT_TRUE(nothing_from_sim());

    g_iface->backdoor(g_state, CROSSLINK_BD_RESET, NULL, 0);
    g_iface->backdoor(g_state, CROSSLINK_BD_SET_DELAY, delay_250, sizeof(delay_250));
    exchange_frame(exchange, 0, payload, sizeof(payload), 2 * SECOND_NS);
    (void)read_from_sim(datagram, sizeof(datagram));
    TEST_ASSERT_EQUAL_UINT64(2 * SECOND_NS + 250000000ULL, crosslink_get_u64(datagram + CROSSLINK_PEER_HEADER_LEN));

    /* Malformed backdoors and unknown commands change nothing. */
    g_iface->backdoor(g_state, CROSSLINK_BD_FORCE_OUTAGE, outage_on, 1);
    g_iface->backdoor(g_state, CROSSLINK_BD_SET_DROP, NULL, 0);
    g_iface->backdoor(g_state, 0x7777, NULL, 0);
    g_iface->backdoor(NULL, CROSSLINK_BD_RESET, NULL, 0);
    TEST_ASSERT_FALSE(sim()->links[0].forced_outage);
    free(exchange);
}

static void test_datagrams_that_are_not_for_this_simulator_are_ignored(void)
{
    uint8_t datagram[CROSSLINK_PEER_HEADER_LEN + 3U * sizeof(double)];
    size_t header;

    /* Wrong magic, wrong destination, unknown source, truncated, and a frame whose length lies. */
    header = peer_datagram(datagram, CROSSLINK_PEER_STATE, SECOND_NS, 1, 0);
    memcpy(datagram + header, g_peer_pos, sizeof(g_peer_pos));
    datagram[0] ^= 0xFF;
    send_to_sim(datagram, sizeof(datagram));
    datagram[0] ^= 0xFF;
    datagram[7] = 3;
    send_to_sim(datagram, sizeof(datagram));
    datagram[7] = 0;
    datagram[6] = 9;
    send_to_sim(datagram, sizeof(datagram));
    datagram[6] = 1;
    send_to_sim(datagram, sizeof(datagram) - 1);
    datagram[4] = 99;
    send_to_sim(datagram, sizeof(datagram));
    datagram[4] = (uint8_t)CROSSLINK_PEER_VERSION;
    send_to_sim(datagram, 4);

    uint8_t frame[CROSSLINK_PEER_HEADER_LEN + 12U + 4U];
    header = peer_datagram(frame, CROSSLINK_PEER_FRAME, SECOND_NS, 1, 0);
    crosslink_put_u64(frame + header, SECOND_NS);
    crosslink_put_u32(frame + header + 8U, 99U);
    send_to_sim(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->on_tick(g_state, SECOND_NS, &g_context));
    TEST_ASSERT_TRUE(sim()->links[0].peer_lost); /* none of them was the neighbor's position */
    TEST_ASSERT_EQUAL_UINT32(0, sim()->links[0].rx_frames);
}

static void test_a_malformed_request_is_rejected_without_failing_the_component(void)
{
    exchange_t *exchange = calloc(1, sizeof(*exchange));

    tick(SECOND_NS);
    memset(exchange->request, 0x55, 12);
    exchange->request_length = 12;
    do_exchange(exchange, SECOND_NS);
    TEST_ASSERT_TRUE(exchange->request_status < 0); /* the device reports a failed completion */

    /* A frame with the right header but the wrong command. */
    exchange->request_length = CROSSLINK_EncodeFrame(0x77, 0, 0, NULL, 0, exchange->request, sizeof(exchange->request));
    do_exchange(exchange, SECOND_NS);
    TEST_ASSERT_TRUE(exchange->request_status < 0);
    free(exchange);
}

static void test_a_power_cycle_drops_frames_waiting_for_the_flight_software(void)
{
    const uint8_t payload[] = {1};

    send_peer_frame(0, TICK_NS, payload, 1);
    tick(TICK_NS);
    TEST_ASSERT_EQUAL_UINT32(1, sim()->links[0].rx_queue.count);
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->power_reset(g_state, TICK_NS));
    TEST_ASSERT_EQUAL_UINT32(0, sim()->links[0].rx_queue.count);

    simulith_power_snapshot_t snapshot;
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->power_snapshot(g_state, TICK_NS, &snapshot));
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->power_set(g_state, 1, TICK_NS));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->power_set(g_state, 7, TICK_NS));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->power_set(NULL, 1, TICK_NS));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->power_reset(NULL, TICK_NS));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->power_snapshot(NULL, TICK_NS, &snapshot));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->power_configure(NULL, NULL));
}

static void test_null_arguments_are_errors_and_actuate_is_a_no_op(void)
{
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->create(NULL));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->on_tick(NULL, 0, &g_context));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->wait_for_service(NULL, -1));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->service(NULL, 0, &g_context));
    TEST_ASSERT_EQUAL_INT(COMPONENT_ERROR, g_iface->actuate(NULL, 0, &g_context));
    TEST_ASSERT_EQUAL_INT(COMPONENT_SUCCESS, g_iface->actuate(g_state, 0, &g_context));
    g_iface->destroy(NULL);
    TEST_ASSERT_EQUAL_INT(COMPONENT_IDLE, g_iface->service(g_state, 0, &g_context));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_interface_describes_a_unique_component_with_service_callbacks);
    RUN_TEST(test_a_tick_sends_the_position_and_uses_the_neighbors_for_the_same_tick);
    RUN_TEST(test_a_neighbor_that_stays_silent_is_given_up_on_once);
    RUN_TEST(test_a_frame_from_the_flight_software_goes_to_the_neighbor_with_its_delivery_time);
    RUN_TEST(test_a_farther_neighbor_delays_the_frame_by_the_light_time);
    RUN_TEST(test_a_frame_from_the_neighbor_waits_until_it_is_due);
    RUN_TEST(test_each_exchange_returns_one_frame_in_delivery_order);
    RUN_TEST(test_during_the_outage_frames_are_refused_and_the_link_reports_down);
    RUN_TEST(test_a_neighbor_behind_the_body_is_occluded);
    RUN_TEST(test_a_neighbor_beyond_the_range_limit_is_out_of_range);
    RUN_TEST(test_a_transmit_to_an_unknown_link_is_ignored);
    RUN_TEST(test_backdoors_force_an_outage_set_loss_and_delay_and_reset);
    RUN_TEST(test_datagrams_that_are_not_for_this_simulator_are_ignored);
    RUN_TEST(test_a_malformed_request_is_rejected_without_failing_the_component);
    RUN_TEST(test_a_power_cycle_drops_frames_waiting_for_the_flight_software);
    RUN_TEST(test_null_arguments_are_errors_and_actuate_is_a_no_op);
    return UNITY_END();
}
