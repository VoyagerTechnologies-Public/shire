#include "crosslink_sim.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/*
 * Crosslink simulator
 * -------------------
 * The flight software's crosslink radio is a UART. It sends the frames BPNode wants to transmit and asks what
 * has arrived. This simulator decides what the link does with each frame, from both vehicles' positions, and
 * hands it to the neighbor's simulator over UDP on the crosslink network.
 *
 * Determinism. The neighbors' simulators run in separate Directors that share one Simulith clock. Each one
 * sends its position for tick T to every neighbor during PREPARE and waits for the neighbor's position for the
 * same tick, so both always evaluate the link from the same pair of positions. A frame is sent in EXECUTE with a
 * delivery time at least one tick later, and the neighbor reads everything sent up to tick T-1 before it
 * handles tick T, because a neighbor's position for tick T follows its frames from earlier ticks on the same
 * path. The delivery time is simulated time, so wall clock speed does not change when a frame is delivered.
 */

/* Forward prototypes to satisfy -Wmissing-prototypes for REGISTER_COMPONENT export */
const component_interface_t* get_crosslink_sim_component_interface(void);
const component_interface_t* get_component_interface(void);

static const crosslink_cfg_link_t crosslink_cfg_links[] = CROSSLINK_CFG_LINKS;

typedef enum
{
    CROSSLINK_COMMAND_ERROR = -1,
    CROSSLINK_COMMAND_SUCCESS = 0,
    CROSSLINK_COMMAND_REJECTED = 1
} crosslink_command_result_t;

/* ---- Datagram helpers ----------------------------------------------------------------------------------------- */

static void crosslink_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void crosslink_put_u64(uint8_t *p, uint64_t v)
{
    crosslink_put_u32(p, (uint32_t)(v >> 32));
    crosslink_put_u32(p + 4, (uint32_t)v);
}

static uint32_t crosslink_get_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t crosslink_get_u64(const uint8_t *p)
{
    return ((uint64_t)crosslink_get_u32(p) << 32) | crosslink_get_u32(p + 4);
}

static uint64_t crosslink_monotonic_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000ULL + (uint64_t)now.tv_nsec / 1000000ULL;
}

static size_t crosslink_peer_header(uint8_t *out, uint8_t type, uint8_t destination, uint64_t tick_ns)
{
    crosslink_put_u32(out, CROSSLINK_PEER_MAGIC);
    out[4] = (uint8_t)CROSSLINK_PEER_VERSION;
    out[5] = type;
    out[6] = (uint8_t)CROSSLINK_CFG_VEHICLE_INDEX;
    out[7] = destination;
    crosslink_put_u64(out + 8, tick_ns);
    return CROSSLINK_PEER_HEADER_LEN;
}

static void crosslink_send_datagram(crosslink_sim_state_t *state, const crosslink_sim_link_t *link, const uint8_t *data,
                                    size_t length)
{
    if (state->udp_fd >= 0)
    {
        /* Best effort: a refused datagram is a lost frame, which the link model is allowed to produce. */
        (void)sendto(state->udp_fd, data, length, 0, (const struct sockaddr *)&link->peer_addr, sizeof(link->peer_addr));
    }
}

/* ---- Link state and logging ----------------------------------------------------------------------------------- */

static const char *crosslink_reason(crosslink_verdict_t verdict)
{
    switch (verdict)
    {
        case CROSSLINK_ADMIT_OK:
            return "clear";
        case CROSSLINK_ADMIT_OUT_OF_RANGE:
            return "range";
        case CROSSLINK_ADMIT_OCCLUDED:
            return "occluded";
        case CROSSLINK_ADMIT_OUTAGE:
            return "outage";
        case CROSSLINK_ADMIT_DROPPED:
            return "dropped";
        default:
            return "unknown";
    }
}

static void crosslink_update_link(crosslink_sim_state_t *state, uint32_t index)
{
    crosslink_sim_link_t *link = &state->links[index];
    crosslink_verdict_t verdict;

    if (link->forced_outage || link->peer_lost || !link->peer_has_state)
    {
        verdict = CROSSLINK_ADMIT_OUTAGE;
    }
    else
    {
        verdict = crosslink_model_state(&link->model, state->own_pos, link->peer_pos, CROSSLINK_CFG_BODY_RADIUS_M,
                                        state->now_ns);
    }
    link->verdict = verdict;

    /* One line for each change, so a log shows when a link went down or came back and why. */
    if (!link->reported || (verdict == CROSSLINK_ADMIT_OK) != (link->reported_verdict == CROSSLINK_ADMIT_OK) ||
        (verdict != CROSSLINK_ADMIT_OK && verdict != link->reported_verdict))
    {
        printf("CROSSLINK_LINK {\"t_s\":%.2f,\"vehicle\":%d,\"peer\":%u,\"state\":\"%s\",\"reason\":\"%s\","
               "\"range_km\":%.1f}\n",
               (double)state->now_ns / 1.0e9, (int)CROSSLINK_CFG_VEHICLE_INDEX, (unsigned int)crosslink_cfg_links[index].peer_index,
               verdict == CROSSLINK_ADMIT_OK ? "up" : "down", crosslink_reason(verdict),
               link->peer_has_state ? crosslink_range_m(state->own_pos, link->peer_pos) / 1000.0 : 0.0);
        fflush(stdout);
        link->reported = true;
        link->reported_verdict = verdict;
    }
}

static uint8_t crosslink_up_mask(const crosslink_sim_state_t *state)
{
    uint8_t mask = 0;

    for (uint32_t i = 0; i < state->num_links; i++)
    {
        if (state->links[i].verdict == CROSSLINK_ADMIT_OK)
        {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}

/* ---- Neighbor exchange ---------------------------------------------------------------------------------------- */

static void crosslink_handle_datagram(crosslink_sim_state_t *state, const uint8_t *data, size_t length)
{
    uint32_t index = 0;
    crosslink_sim_link_t *link;
    uint64_t tick_ns;

    if (length < CROSSLINK_PEER_HEADER_LEN || crosslink_get_u32(data) != CROSSLINK_PEER_MAGIC ||
        data[4] != CROSSLINK_PEER_VERSION || data[7] != (uint8_t)CROSSLINK_CFG_VEHICLE_INDEX)
    {
        return;
    }
    while (index < state->num_links && crosslink_cfg_links[index].peer_index != data[6])
    {
        index++;
    }
    if (index == state->num_links)
    {
        return;
    }
    link = &state->links[index];
    tick_ns = crosslink_get_u64(data + 8);

    if (data[5] == CROSSLINK_PEER_STATE && length == CROSSLINK_PEER_HEADER_LEN + 3U * sizeof(double))
    {
        memcpy(link->peer_pos, data + CROSSLINK_PEER_HEADER_LEN, sizeof(link->peer_pos));
        link->peer_state_ns = tick_ns;
        link->peer_has_state = true;
        link->peer_lost = false;
    }
    else if (data[5] == CROSSLINK_PEER_FRAME && length >= CROSSLINK_PEER_HEADER_LEN + 12U)
    {
        uint64_t deliver_ns = crosslink_get_u64(data + CROSSLINK_PEER_HEADER_LEN);
        uint32_t frame_length = crosslink_get_u32(data + CROSSLINK_PEER_HEADER_LEN + 8U);

        if (length == CROSSLINK_PEER_HEADER_LEN + 12U + frame_length &&
            crosslink_queue_push(&link->rx_queue, deliver_ns, data + CROSSLINK_PEER_HEADER_LEN + 12U, frame_length))
        {
            link->rx_frames++;
        }
    }
}

/* Reads every datagram that is waiting. */
static void crosslink_drain(crosslink_sim_state_t *state)
{
    uint8_t buffer[CROSSLINK_PEER_HEADER_LEN + 12U + CROSSLINK_MAX_FRAME];

    for (;;)
    {
        ssize_t received = recv(state->udp_fd, buffer, sizeof(buffer), 0);

        if (received < 0)
        {
            return; /* EAGAIN, or a socket error that the next tick will meet again */
        }
        crosslink_handle_datagram(state, buffer, (size_t)received);
    }
}

static void crosslink_send_state(crosslink_sim_state_t *state)
{
    uint8_t datagram[CROSSLINK_PEER_HEADER_LEN + 3U * sizeof(double)];

    for (uint32_t i = 0; i < state->num_links; i++)
    {
        if (state->links[i].peer_lost)
        {
            continue;
        }
        crosslink_peer_header(datagram, CROSSLINK_PEER_STATE, crosslink_cfg_links[i].peer_index, state->now_ns);
        memcpy(datagram + CROSSLINK_PEER_HEADER_LEN, state->own_pos, sizeof(state->own_pos));
        crosslink_send_datagram(state, &state->links[i], datagram, sizeof(datagram));
    }
}

static bool crosslink_waiting_for_peer(const crosslink_sim_state_t *state)
{
    for (uint32_t i = 0; i < state->num_links; i++)
    {
        const crosslink_sim_link_t *link = &state->links[i];

        if (!link->peer_lost && (!link->peer_has_state || link->peer_state_ns < state->now_ns))
        {
            return true;
        }
    }
    return false;
}

/* Waits for every neighbor's position for this tick. A neighbor that does not answer within the deadline is
 * treated as down from then on (its position will not be waited for again until it speaks). */
static void crosslink_wait_for_peers(crosslink_sim_state_t *state)
{
    uint64_t started_ms = crosslink_monotonic_ms();

    crosslink_drain(state);
    while (crosslink_waiting_for_peer(state))
    {
        uint64_t elapsed_ms = crosslink_monotonic_ms() - started_ms;
        struct pollfd item = {state->udp_fd, POLLIN, 0};

        if (elapsed_ms >= CROSSLINK_SIM_PEER_WAIT_MS)
        {
            for (uint32_t i = 0; i < state->num_links; i++)
            {
                crosslink_sim_link_t *link = &state->links[i];

                if (!link->peer_lost && (!link->peer_has_state || link->peer_state_ns < state->now_ns))
                {
                    link->peer_lost = true;
                    printf("CROSSLINK SIM: vehicle %d gave up waiting for neighbor %u at %.2f s\n",
                           (int)CROSSLINK_CFG_VEHICLE_INDEX, (unsigned int)crosslink_cfg_links[i].peer_index,
                           (double)state->now_ns / 1.0e9);
                    fflush(stdout);
                }
            }
            return;
        }
        if (poll(&item, 1, (int)(CROSSLINK_SIM_PEER_WAIT_MS - elapsed_ms)) > 0)
        {
            crosslink_drain(state);
        }
    }
}

/* ---- Frames from the flight software -------------------------------------------------------------------------- */

static void crosslink_transmit(crosslink_sim_state_t *state, uint8_t index, const uint8_t *payload, uint16_t length)
{
    crosslink_sim_link_t *link;
    crosslink_decision_t decision;
    uint8_t datagram[CROSSLINK_PEER_HEADER_LEN + 12U + CROSSLINK_MAX_FRAME];

    if (index >= state->num_links)
    {
        return;
    }
    link = &state->links[index];

    if (link->forced_outage || link->peer_lost || !link->peer_has_state)
    {
        link->tx_refused++;
        return;
    }
    decision = crosslink_model_admit(&link->model, state->own_pos, link->peer_pos, CROSSLINK_CFG_BODY_RADIUS_M,
                                     state->now_ns);
    if (decision.verdict == CROSSLINK_ADMIT_DROPPED)
    {
        link->tx_dropped++;
        return;
    }
    if (decision.verdict != CROSSLINK_ADMIT_OK)
    {
        link->tx_refused++;
        return;
    }

    crosslink_peer_header(datagram, CROSSLINK_PEER_FRAME, crosslink_cfg_links[index].peer_index, state->now_ns);
    crosslink_put_u64(datagram + CROSSLINK_PEER_HEADER_LEN, state->now_ns + decision.delay_ns);
    crosslink_put_u32(datagram + CROSSLINK_PEER_HEADER_LEN + 8U, length);
    if (length > 0U)
    {
        memcpy(datagram + CROSSLINK_PEER_HEADER_LEN + 12U, payload, length);
    }
    crosslink_send_datagram(state, link, datagram, CROSSLINK_PEER_HEADER_LEN + 12U + length);
    link->tx_frames++;
}

/* Sends the response for one exchange: the earliest frame that has come due on any link, or an empty one. */
static int crosslink_send_response(crosslink_sim_state_t *state)
{
    uint8_t response[CROSSLINK_DEVICE_MAX_FRAME];
    uint8_t link_index = CROSSLINK_DEVICE_NO_LINK;
    const crosslink_frame_t *due = NULL;
    size_t length;

    for (uint32_t i = 0; i < state->num_links; i++)
    {
        const crosslink_frame_t *candidate = crosslink_queue_peek_due(&state->links[i].rx_queue, state->now_ns);

        if (candidate && (!due || candidate->deliver_ns < due->deliver_ns))
        {
            due = candidate;
            link_index = (uint8_t)i;
        }
    }

    length = CROSSLINK_EncodeFrame(CROSSLINK_DEVICE_EXCHANGE_CMD, link_index, crosslink_up_mask(state),
                                   due ? due->data : NULL, due ? (uint16_t)due->len : 0U, response, sizeof(response));
    if (length == 0U)
    {
        return SIMULITH_TRANSPORT_ERROR;
    }
    if (simulith_transport_send(&state->uart_port, response, length) != (int)length)
    {
        return SIMULITH_TRANSPORT_ERROR;
    }
    if (due)
    {
        crosslink_queue_pop(&state->links[link_index].rx_queue);
    }
    return SIMULITH_TRANSPORT_SUCCESS;
}

static crosslink_command_result_t crosslink_handle_command(crosslink_sim_state_t *state, const uint8_t *data,
                                                           size_t length)
{
    crosslink_device_frame_t frame;

    if (!state || !data)
    {
        return CROSSLINK_COMMAND_ERROR;
    }
    if (CROSSLINK_DecodeFrame(data, length, &frame) != 0 || frame.cmd != CROSSLINK_DEVICE_EXCHANGE_CMD)
    {
        printf("CROSSLINK SIM: Rejected a malformed request of %zu bytes\n", length);
        return CROSSLINK_COMMAND_REJECTED;
    }
    if (frame.length > 0U)
    {
        crosslink_transmit(state, frame.link, frame.payload, frame.length);
    }
    return crosslink_send_response(state) == SIMULITH_TRANSPORT_SUCCESS ? CROSSLINK_COMMAND_SUCCESS
                                                                         : CROSSLINK_COMMAND_ERROR;
}

/* ---- Component callbacks -------------------------------------------------------------------------------------- */

static int crosslink_sim_component_on_tick(component_state_t *component_state, uint64_t tick_time_ns,
                                           const simulith_42_context_t *context_42)
{
    crosslink_sim_state_t *state = (crosslink_sim_state_t *)component_state;

    if (!state)
    {
        return COMPONENT_ERROR;
    }
    state->now_ns = tick_time_ns;
    if (context_42 && context_42->valid)
    {
        memcpy(state->own_pos, context_42->pos_n, sizeof(state->own_pos));
        state->own_valid = true;
    }

    if (state->num_links > 0U && state->udp_fd >= 0)
    {
        crosslink_send_state(state);
        crosslink_wait_for_peers(state);
    }
    for (uint32_t i = 0; i < state->num_links; i++)
    {
        crosslink_update_link(state, i);
    }
    return COMPONENT_SUCCESS;
}

static int crosslink_sim_component_wait_for_service(component_state_t *component_state, int interrupt_fd)
{
    crosslink_sim_state_t *state = (crosslink_sim_state_t *)component_state;

    if (!state)
    {
        return COMPONENT_ERROR;
    }
    transport_port_t *ports[] = {&state->uart_port};
    return simulith_transport_wait_for_request(ports, 1U, interrupt_fd);
}

static int crosslink_sim_component_service(component_state_t *component_state, uint64_t tick_time_ns,
                                           const simulith_42_context_t *context_42)
{
    crosslink_sim_state_t *state = (crosslink_sim_state_t *)component_state;
    uint8_t data[SIMULITH_TRANSPORT_BUFFER_SIZE];
    int bytes;
    uint64_t transaction_id;

    (void)context_42;
    if (!state)
    {
        return COMPONENT_ERROR;
    }
    state->now_ns = tick_time_ns;
    bytes = simulith_transport_receive_request(&state->uart_port, data, sizeof(data), &transaction_id);
    if (bytes > 0)
    {
        crosslink_command_result_t command_status = simulith_power_ready(&state->power, tick_time_ns)
                                                        ? crosslink_handle_command(state, data, (size_t)bytes)
                                                        : CROSSLINK_COMMAND_REJECTED;
        int completion_status =
            command_status == CROSSLINK_COMMAND_SUCCESS ? SIMULITH_TRANSPORT_SUCCESS : SIMULITH_TRANSPORT_ERROR;

        simulith_power_record(&state->power, command_status == CROSSLINK_COMMAND_SUCCESS, tick_time_ns);
        if (simulith_transport_complete_request(&state->uart_port, transaction_id, completion_status) !=
            SIMULITH_TRANSPORT_SUCCESS)
        {
            return COMPONENT_ERROR;
        }
        return command_status == CROSSLINK_COMMAND_ERROR ? COMPONENT_ERROR : COMPONENT_WORK;
    }
    if (bytes < 0)
    {
        return COMPONENT_ERROR;
    }
    return COMPONENT_IDLE;
}

static void crosslink_clear_overrides(crosslink_sim_state_t *state, bool clear_frames)
{
    for (uint32_t i = 0; i < state->num_links; i++)
    {
        crosslink_sim_link_t *link = &state->links[i];

        link->forced_outage = false;
        link->model.base_drop_ppm = crosslink_cfg_links[i].drop_ppm;
        link->model.fixed_delay_ns = crosslink_cfg_links[i].fixed_delay_ns;
        if (clear_frames)
        {
            crosslink_queue_clear(&link->rx_queue);
        }
    }
}

static bool crosslink_link_selected(const crosslink_sim_state_t *state, uint8_t selector, uint32_t index)
{
    return index < state->num_links && (selector == CROSSLINK_DEVICE_NO_LINK || selector == index);
}

static void crosslink_sim_backdoor(component_state_t *component_state, uint16_t cmd_id, const uint8_t *payload,
                                   uint16_t payload_len)
{
    crosslink_sim_state_t *state = (crosslink_sim_state_t *)component_state;

    if (!state)
    {
        return;
    }
    switch (cmd_id)
    {
        case CROSSLINK_BD_FORCE_OUTAGE:
            if (payload && payload_len >= 2U)
            {
                for (uint32_t i = 0; i < state->num_links; i++)
                {
                    if (crosslink_link_selected(state, payload[0], i))
                    {
                        state->links[i].forced_outage = payload[1] != 0U;
                    }
                }
                printf("CROSSLINK SIM BACKDOOR: forced outage %s\n", payload[1] != 0U ? "ON" : "OFF");
            }
            break;

        case CROSSLINK_BD_SET_DROP:
        case CROSSLINK_BD_SET_DELAY:
            if (payload && payload_len >= 5U)
            {
                uint32_t value = crosslink_get_u32(payload + 1);

                for (uint32_t i = 0; i < state->num_links; i++)
                {
                    if (!crosslink_link_selected(state, payload[0], i))
                    {
                        continue;
                    }
                    if (cmd_id == CROSSLINK_BD_SET_DROP)
                    {
                        state->links[i].model.base_drop_ppm = value;
                    }
                    else
                    {
                        /* Zero goes back to the configured delay. */
                        state->links[i].model.fixed_delay_ns =
                            (value > 0U) ? (uint64_t)value * 1000000ULL : crosslink_cfg_links[i].fixed_delay_ns;
                    }
                }
                printf("CROSSLINK SIM BACKDOOR: %s set to %u\n", cmd_id == CROSSLINK_BD_SET_DROP ? "drop (ppm)" : "delay (ms)",
                       (unsigned int)value);
            }
            break;

        case CROSSLINK_BD_RESET:
            crosslink_clear_overrides(state, true);
            printf("CROSSLINK SIM BACKDOOR: reset\n");
            break;

        default:
            break;
    }
    fflush(stdout);
}

/* ---- Setup ---------------------------------------------------------------------------------------------------- */

static void crosslink_init_links(crosslink_sim_state_t *state)
{
    state->num_links = CROSSLINK_CFG_NUM_LINKS;
    if (state->num_links > CROSSLINK_DEVICE_MAX_LINKS)
    {
        state->num_links = CROSSLINK_DEVICE_MAX_LINKS;
    }

    for (uint32_t i = 0; i < state->num_links; i++)
    {
        const crosslink_cfg_link_t *cfg = &crosslink_cfg_links[i];
        crosslink_sim_link_t *link = &state->links[i];

        link->peer_addr.sin_family = AF_INET;
        link->peer_addr.sin_port = htons((uint16_t)CROSSLINK_CFG_PEER_PORT);
        (void)inet_pton(AF_INET, cfg->peer_address, &link->peer_addr.sin_addr);

        link->model.max_range_m = cfg->max_range_m;
        link->model.fixed_delay_ns = cfg->fixed_delay_ns;
        link->model.min_delay_ns = CROSSLINK_SIM_TICK_NS;
        link->model.base_drop_ppm = cfg->drop_ppm;
        crosslink_model_seed(&link->model, cfg->seed);
        for (uint32_t d = 0; d < cfg->num_disruptions && d < CROSSLINK_CFG_MAX_DISRUPTIONS; d++)
        {
            crosslink_disruption_t disruption = {cfg->disruptions[d].type, cfg->disruptions[d].start_ns,
                                                 cfg->disruptions[d].end_ns, cfg->disruptions[d].drop_ppm,
                                                 cfg->disruptions[d].delay_ns};

            (void)crosslink_model_add_disruption(&link->model, &disruption);
        }
        link->verdict = CROSSLINK_ADMIT_OUTAGE;
    }
}

static int crosslink_open_udp(crosslink_sim_state_t *state)
{
    struct sockaddr_in local;
    int enable = 1;
    int flags;

    state->udp_fd = -1;
    if (state->num_links == 0U)
    {
        return CROSSLINK_SIM_SUCCESS;
    }

    state->udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (state->udp_fd < 0)
    {
        return CROSSLINK_SIM_ERROR;
    }
    (void)setsockopt(state->udp_fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons((uint16_t)CROSSLINK_CFG_PEER_PORT);
    flags = fcntl(state->udp_fd, F_GETFL, 0);
    if (bind(state->udp_fd, (struct sockaddr *)&local, sizeof(local)) < 0 || flags < 0 ||
        fcntl(state->udp_fd, F_SETFL, flags | O_NONBLOCK) < 0)
    {
        printf("CROSSLINK SIM: Failed to open the crosslink socket on port %d: %s\n", (int)CROSSLINK_CFG_PEER_PORT,
               strerror(errno));
        close(state->udp_fd);
        state->udp_fd = -1;
        return CROSSLINK_SIM_ERROR;
    }
    return CROSSLINK_SIM_SUCCESS;
}

static int crosslink_sim_initialize_state(crosslink_sim_state_t *state)
{
    if (!state)
    {
        return CROSSLINK_SIM_ERROR;
    }
    memset(state, 0, sizeof(crosslink_sim_state_t));
    state->udp_fd = -1;

    snprintf(state->uart_port.name, sizeof(state->uart_port.name), "crosslink_sim_uart%d", CROSSLINK_CFG_HANDLE);
    snprintf(state->uart_port.address, sizeof(state->uart_port.address), "ipc:///tmp/simulith_pub:%d",
             SIMULITH_UART_BASE_PORT + CROSSLINK_CFG_HANDLE);
    state->uart_port.is_server = 1;
    if (simulith_transport_init(&state->uart_port) < 0)
    {
        printf("CROSSLINK SIM: Failed to initialize Simulith UART server\n");
        return CROSSLINK_SIM_ERROR;
    }

    crosslink_init_links(state);
    if (crosslink_open_udp(state) != CROSSLINK_SIM_SUCCESS)
    {
        simulith_transport_close(&state->uart_port);
        return CROSSLINK_SIM_ERROR;
    }

    printf("CROSSLINK SIM: Initialized as %s with %u link(s)\n", state->uart_port.name, (unsigned int)state->num_links);
    return CROSSLINK_SIM_SUCCESS;
}

static int crosslink_sim_component_create(component_state_t **state)
{
    crosslink_sim_state_t *crosslink_state;

    if (!state)
    {
        return COMPONENT_ERROR;
    }

    *state = NULL;
    crosslink_state = malloc(sizeof(crosslink_sim_state_t));
    if (!crosslink_state)
    {
        return COMPONENT_ERROR;
    }
    if (crosslink_sim_initialize_state(crosslink_state) != CROSSLINK_SIM_SUCCESS)
    {
        free(crosslink_state);
        return COMPONENT_ERROR;
    }

    *state = (component_state_t *)crosslink_state;
    return COMPONENT_SUCCESS;
}

/* The crosslink radio has no actuators. */
static int crosslink_sim_component_actuate(component_state_t *component_state, uint64_t tick_time_ns,
                                           const simulith_42_context_t *context_42)
{
    if (!component_state)
    {
        return COMPONENT_ERROR;
    }
    (void)tick_time_ns;
    (void)context_42;
    return COMPONENT_SUCCESS;
}

static void crosslink_sim_component_destroy(component_state_t *state)
{
    crosslink_sim_state_t *crosslink_state = (crosslink_sim_state_t *)state;

    if (!crosslink_state)
    {
        return;
    }
    if (crosslink_state->udp_fd >= 0)
    {
        close(crosslink_state->udp_fd);
    }
    simulith_transport_close(&crosslink_state->uart_port);
    free(crosslink_state);
}

/* ---- Power ---------------------------------------------------------------------------------------------------- */

static int crosslink_power_configure(component_state_t *state, const simulith_power_load_config_t *config)
{
    if (!state || !config)
    {
        return COMPONENT_ERROR;
    }
    simulith_power_configure(&((crosslink_sim_state_t *)state)->power, config);
    return COMPONENT_SUCCESS;
}

/* A power cycle empties the radio's buffers, so frames waiting for the flight software are lost. */
static int crosslink_power_reset(component_state_t *state, uint64_t ns)
{
    crosslink_sim_state_t *s = (crosslink_sim_state_t *)state;

    (void)ns;
    if (!s)
    {
        return COMPONENT_ERROR;
    }
    s->uart_port.rx_buf_len = 0;
    memset(s->uart_port.rx_buf, 0, sizeof(s->uart_port.rx_buf));
    crosslink_clear_overrides(s, true);
    return COMPONENT_SUCCESS;
}

static int crosslink_power_set(component_state_t *state, int on, uint64_t ns)
{
    crosslink_sim_state_t *s = (crosslink_sim_state_t *)state;

    if (!s || (on != 0 && on != 1))
    {
        return COMPONENT_ERROR;
    }
    return simulith_power_set(&s->power, on, ns) ? crosslink_power_reset(state, ns) : COMPONENT_SUCCESS;
}

static int crosslink_power_snapshot(component_state_t *state, uint64_t ns, simulith_power_snapshot_t *snapshot)
{
    if (!state || !snapshot)
    {
        return COMPONENT_ERROR;
    }
    simulith_power_snapshot(&((crosslink_sim_state_t *)state)->power, 0, ns, snapshot);
    return COMPONENT_SUCCESS;
}

static const component_interface_t crosslink_sim_interface = {
    .api_version = SIMULITH_COMPONENT_API_VERSION,
    .struct_size = sizeof(component_interface_t),
    .name = "crosslink_sim",
    .description = "Crosslink radio simulation: vehicle to vehicle links with range, light time and outages",
    .create = crosslink_sim_component_create,
    .on_tick = crosslink_sim_component_on_tick,
    .wait_for_service = crosslink_sim_component_wait_for_service,
    .service = crosslink_sim_component_service,
    .actuate = crosslink_sim_component_actuate,
    .destroy = crosslink_sim_component_destroy,
    .backdoor = crosslink_sim_backdoor,
    .power_configure = crosslink_power_configure,
    .power_set = crosslink_power_set,
    .power_reset = crosslink_power_reset,
    .power_snapshot = crosslink_power_snapshot};

/** Return the crosslink-named registration alias used by component-specific tools. */
REGISTER_COMPONENT(crosslink_sim)
{
    return &crosslink_sim_interface;
}

/** Return the standard registration symbol resolved by the director loader. */
__attribute__((visibility("default")))
const component_interface_t *get_component_interface(void)
{
    return &crosslink_sim_interface;
}
