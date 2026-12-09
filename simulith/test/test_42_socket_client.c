#define _GNU_SOURCE /* RTLD_NEXT, for the resolver override below */
#include "simulith_42_socket_client.h"
#include "shire_ipc_protocol.h"
#include "unity.h"

#include <dlfcn.h>
#include <netdb.h>
#include <pthread.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* The tests pass 256.256.256.256 to prove an invalid host is rejected. Answer
 * that name here, as unresolvable, so the rejection never waits on a real
 * resolver. This executable's definition takes precedence over libc's for the
 * call made from libsimulith.so; every other name still reaches libc. */
struct hostent *gethostbyname(const char *name)
{
    static struct hostent *(*real_gethostbyname)(const char *);
    if (name != NULL && strcmp(name, "256.256.256.256") == 0)
        return NULL;
    if (real_gethostbyname == NULL)
        real_gethostbyname = (struct hostent *(*)(const char *))dlsym(RTLD_NEXT, "gethostbyname");
    return real_gethostbyname(name);
}

typedef struct
{
    int listen_fd;
    char batch[2048];
    char empty[64];
} fake_42_t;

typedef struct
{
    int listen_fd;
    shire_ipc_commands_t batch;
    shire_ipc_commands_t empty;
} fake_binary_42_t;

typedef enum
{
    BINARY_BAD_STATE_HEADER,
    BINARY_TRUNCATED_STATE,
    BINARY_BAD_BATCH_ACK,
    BINARY_BAD_EMPTY_ACK,
} binary_fault_t;

typedef struct
{
    int listen_fd;
    binary_fault_t fault;
} faulty_binary_42_t;

static int recv_exact_bytes(int socket_fd, void *buffer, size_t length);
static int recv_until_endmsg(int socket_fd, char *buffer, size_t capacity);

static int recv_binary_commands(int socket_fd, shire_ipc_commands_t *frame)
{
    memset(frame, 0, sizeof(*frame));
    if (recv_exact_bytes(socket_fd, &frame->header,
                         sizeof(frame->header)) != 0 ||
        frame->header.payload_size >
            sizeof(*frame) - sizeof(frame->header))
        return -1;
    return recv_exact_bytes(socket_fd, &frame->count,
                            frame->header.payload_size);
}

static void *fake_42_server(void *arg)
{
    fake_42_t *server = arg;
    int client = accept(server->listen_fd, NULL, NULL);
    if (client < 0)
        return NULL;

    static const char state[] =
        "TIME 2026-001-01:02:03.500\n"
        "SC[0].qn = [1 0 0 0]\n"
        "SC[0].wn = [1 2 3]\n"
        "Orb[0].PosN = [4 5 6]\n"
        "Orb[0].VelN = [7 8 9]\n"
        "SC[0].svb = [0 0 1]\n"
        "SC[0].bvb = [10 11 12]\n"
        "SC[0].Hvb = [13 14 15]\n"
        "[ENDMSG]\n";
    send(client, state, sizeof(state) - 1, 0);

    char ack[4] = {0};
    if (recv_exact_bytes(client, ack, sizeof(ack)) != 0 ||
        recv_until_endmsg(client, server->batch, sizeof(server->batch)) != 0) {
        close(client);
        return NULL;
    }
    send(client, "Ack", 4, 0);
    if (recv_until_endmsg(client, server->empty, sizeof(server->empty)) != 0) {
        close(client);
        return NULL;
    }
    send(client, "Ack", 4, 0);
    close(client);
    return NULL;
}

static void *fake_binary_42_server(void *arg)
{
    fake_binary_42_t *server = arg;
    int client = accept(server->listen_fd, NULL, NULL);
    if (client < 0) return NULL;
    shire_ipc_state_t state;
    memset(&state, 0, sizeof(state));
    state.header.magic = SHIRE_IPC_MAGIC;
    state.header.version = SHIRE_IPC_VERSION;
    state.header.type = SHIRE_IPC_STATE;
    state.header.payload_size = (uint32_t)(sizeof(state) - sizeof(state.header));
    state.sim_time = 12.5;
    state.utc_civil_time = 748177200.0;
    state.qn[0] = 1.0;
    state.pos_n[2] = 6.0;
    const double cwn[3][3] = {
        {0.125, -0.25, 0.375},
        {-0.5, 0.625, -0.75},
        {0.875, -1.0, 1.125},
    };
    memcpy(state.cwn, cwn, sizeof(cwn));
    state.sun_vector_body[2] = 1.0;
    state.mass = 42.25;
    state.cm[1] = 0.125;
    state.inertia[2][2] = 9.5;
    state.eclipse = 1;
    state.atmo_density = 1.25e-12;
    send(client, &state, sizeof(state), 0);
    shire_ipc_ack_t ack;
    memset(&ack, 0, sizeof(ack));
    ack.header.magic = SHIRE_IPC_MAGIC;
    ack.header.version = SHIRE_IPC_VERSION;
    ack.header.type = SHIRE_IPC_ACK;
    ack.header.payload_size = (uint32_t)(sizeof(ack) - sizeof(ack.header));
    if (recv_binary_commands(client, &server->batch) == 0)
        send(client, &ack, sizeof(ack), 0);
    if (recv_binary_commands(client, &server->empty) == 0)
        send(client, &ack, sizeof(ack), 0);
    close(client);
    return NULL;
}

static void *faulty_binary_42_server(void *arg)
{
    faulty_binary_42_t *server = arg;
    int client = accept(server->listen_fd, NULL, NULL);
    if (client < 0)
        return NULL;

    shire_ipc_state_t state;
    memset(&state, 0, sizeof(state));
    state.header.magic = SHIRE_IPC_MAGIC;
    state.header.version = SHIRE_IPC_VERSION;
    state.header.type = SHIRE_IPC_STATE;
    state.header.payload_size = (uint32_t)(sizeof(state) - sizeof(state.header));
    if (server->fault == BINARY_BAD_STATE_HEADER)
        state.header.magic = 0;
    size_t state_size = server->fault == BINARY_TRUNCATED_STATE ?
        sizeof(state) / 2U : sizeof(state);
    send(client, &state, state_size, 0);
    if (server->fault == BINARY_BAD_STATE_HEADER ||
        server->fault == BINARY_TRUNCATED_STATE)
    {
        close(client);
        return NULL;
    }

    shire_ipc_commands_t commands;
    if (recv_binary_commands(client, &commands) == 0)
    {
        shire_ipc_ack_t ack;
        memset(&ack, 0, sizeof(ack));
        ack.header.magic = SHIRE_IPC_MAGIC;
        ack.header.version = SHIRE_IPC_VERSION;
        ack.header.type = SHIRE_IPC_ACK;
        ack.header.payload_size = (uint32_t)(sizeof(ack) - sizeof(ack.header));
        ack.status = 1;
        send(client, &ack, sizeof(ack), 0);
    }
    close(client);
    return NULL;
}

static void *closing_42_server(void *arg)
{
    int listen_fd = *(int *)arg;
    int client = accept(listen_fd, NULL, NULL);
    if (client >= 0)
        close(client);
    return NULL;
}

static int recv_exact_bytes(int socket_fd, void *buffer, size_t length)
{
    size_t received = 0;
    while (received < length) {
        ssize_t count = recv(socket_fd, (uint8_t *)buffer + received,
                             length - received, 0);
        if (count <= 0)
            return -1;
        received += (size_t)count;
    }
    return 0;
}

static int recv_until_endmsg(int socket_fd, char *buffer, size_t capacity)
{
    size_t used = 0;
    buffer[0] = '\0';
    while (used < capacity - 1) {
        ssize_t count = recv(socket_fd, buffer + used, capacity - 1 - used, 0);
        if (count <= 0)
            return -1;
        used += (size_t)count;
        buffer[used] = '\0';
        if (strstr(buffer, "[ENDMSG]\n"))
            return 0;
    }
    return -1;
}

static void *close_before_command_ack_server(void *arg)
{
    int listen_fd = *(int *)arg;
    int client = accept(listen_fd, NULL, NULL);
    if (client < 0)
        return NULL;
    static const char state[] =
        "TIME 2026-001-00:00:01.0\nSC[0].svb = [1 0 0]\n[ENDMSG]\n";
    char buffer[2048];
    send(client, state, sizeof(state) - 1, 0);
    if (recv_exact_bytes(client, buffer, 4) == 0)
        (void)recv(client, buffer, sizeof(buffer), 0);
    close(client);
    return NULL;
}

static int open_tcp_listener(uint16_t *port)
{
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0)
        return -1;

    int reuse = 1;
    (void)setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (bind(listen_fd, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listen_fd, 1) != 0)
    {
        close(listen_fd);
        return -1;
    }

    socklen_t address_length = sizeof(address);
    if (getsockname(listen_fd, (struct sockaddr *)&address, &address_length) != 0)
    {
        close(listen_fd);
        return -1;
    }
    *port = ntohs(address.sin_port);
    return listen_fd;
}

void setUp(void)
{
    setenv("FORTYTWO_IPC_MODE", "text", 1);
    simulith_42_cleanup();
    setenv("SIMULITH_42_RECONNECT_ATTEMPTS", "1", 1);
    setenv("SIMULITH_42_RECONNECT_DELAY_MS", "0", 1);
}

void tearDown(void)
{
    simulith_42_cleanup();
    unsetenv("FORTYTWO_IPC_MODE");
}

static void test_parse_state_fields_and_eclipse(void)
{
    simulith_42_context_t context;
    TEST_ASSERT_EQUAL_INT(0, simulith_42_parse_state_for_test(
        "TIME 2026-001-02:03:04.25\nSC[0].svb = [0 0 0]\n", &context));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7384.25f, (float)context.sim_time);
    /* dyn_time is the full calendar-anchored time (year + day-of-year +
       time-of-day), not just the time-of-day sim_time holds -- see
       civil_calendar_to_seconds_since_j2000(). Expected value computed
       independently: seconds from 2000-01-01T12:00:00Z to
       2026-01-01T02:03:04.25Z. Compared in double precision (not the
       usual float-cast pattern) since dyn_time is large enough here that
       a float32 round-trip alone would swamp a tight tolerance. */
    TEST_ASSERT_TRUE(fabs(context.dyn_time - 820504984.25) < 0.01);
    TEST_ASSERT_EQUAL_INT(1, context.valid);
    TEST_ASSERT_EQUAL_INT(1, context.eclipse);
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_parse_state_for_test(NULL, &context));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_parse_state_for_test("", NULL));
}

/* Independently computed UTC offsets include the Gregorian century rules
 * and dates before the J2000 epoch. */
static void test_calendar_epoch_and_leap_centuries(void)
{
    const struct { const char *text; double seconds; } cases[] = {
        {"TIME 1999-365-12:00:00\n", -86400.0},
        {"TIME 1900-060-12:00:00\n", -3150576000.0},
        {"TIME 2000-001-12:00:00\n", 0.0},
        {"TIME 2000-060-12:00:00\n", 5097600.0},
        {"TIME 2100-060-12:00:00\n", 3160857600.0},
        {"TIME 2400-060-12:00:00\n", 12627878400.0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        simulith_42_context_t context;
        TEST_ASSERT_EQUAL_INT(0, simulith_42_parse_state_for_test(cases[i].text, &context));
        TEST_ASSERT_TRUE(fabs(context.dyn_time - cases[i].seconds) < 1e-6);
        TEST_ASSERT_TRUE(fabs(context.sim_time - 43200) < 1e-6);
        TEST_ASSERT_EQUAL_INT(1, context.valid);
    }
}

static void test_truncated_time_line_is_rejected(void)
{
    simulith_42_context_t context;
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_parse_state_for_test(
        "TIME 2026-001-02:03\nSC[0].svb = [1 0 0]\n", &context));
}

static void test_unconnected_and_invalid_connections(void)
{
    simulith_42_context_t context;
    simulith_42_command_t command = {0};
    char long_path[256];
    memset(long_path, 'x', sizeof(long_path));
    long_path[0] = '/';
    long_path[sizeof(long_path) - 1] = '\0';

    TEST_ASSERT_EQUAL_INT(-1, simulith_42_request_state(NULL));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_request_state(&context));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_empty_commands());
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_command_batch(&command, 1));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init(long_path, 0));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("127.0.0.1", 0));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("127.0.0.1", 65536));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("256.256.256.256", 1));
    setenv("SIMULITH_42_RECONNECT_ATTEMPTS", "2", 1);
    setenv("SIMULITH_42_RECONNECT_DELAY_MS", "1", 1);
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("/tmp/shire-missing-42.sock", 0));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_is_connected());
}

static void test_unix_connection_state_and_commands(void)
{
    char directory[] = "/tmp/shire-42-test-XXXXXX";
    TEST_ASSERT_NOT_NULL(mkdtemp(directory));

    char path[108];
    snprintf(path, sizeof(path), "%s/socket", directory);
    int listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);

    struct sockaddr_un address;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strncpy(address.sun_path, path, sizeof(address.sun_path) - 1);
    TEST_ASSERT_EQUAL_INT(0, bind(listen_fd, (struct sockaddr *)&address, sizeof(address)));
    TEST_ASSERT_EQUAL_INT(0, listen(listen_fd, 1));

    fake_42_t server = {.listen_fd = listen_fd};
    pthread_t thread;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, fake_42_server, &server));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_init(path, 0));
    TEST_ASSERT_EQUAL_INT(1, simulith_42_is_connected());

    simulith_42_context_t context;
    TEST_ASSERT_EQUAL_INT(0, simulith_42_request_state(&context));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 3723.5f, (float)context.sim_time);
    /* Server's "TIME 2026-001-01:02:03.500" line; expected value is
       seconds from 2000-01-01T12:00:00Z to 2026-01-01T01:02:03.500Z. */
    TEST_ASSERT_TRUE(fabs(context.dyn_time - 820501323.5) < 0.01);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.0f, (float)context.pos_n[2]);
    TEST_ASSERT_EQUAL_INT(0, context.eclipse);

    simulith_42_command_t commands[4] = {0};
    commands[0].valid = 1;
    commands[0].type = SIMULITH_42_CMD_WHEEL_TORQUE;
    commands[0].spacecraft_id = 2;
    commands[0].cmd.wheel.enable_mask = 0x3;
    commands[0].cmd.wheel.torque[0] = 1.25;
    commands[1].valid = 1;
    commands[1].type = SIMULITH_42_CMD_MTB_TORQUE;
    commands[1].cmd.mtb.enable_mask = 0x1;
    commands[1].cmd.mtb.dipole[0] = 2.5;
    commands[2].valid = 0;
    commands[3].valid = 1;
    commands[3].type = SIMULITH_42_CMD_SET_MODE;
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_command_batch(commands, 4));
    commands[3].valid = 0;
    TEST_ASSERT_EQUAL_INT(0, simulith_42_send_command_batch(commands, 4));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_send_empty_commands());

    pthread_join(thread, NULL);
    TEST_ASSERT_NOT_NULL(strstr(server.batch, "Whl[0].Tcmd"));
    TEST_ASSERT_NOT_NULL(strstr(server.batch, "MTB[0].Mcmd"));
    TEST_ASSERT_NOT_NULL(strstr(server.batch, "[ENDMSG]"));
    TEST_ASSERT_NOT_NULL(strstr(server.empty, "[ENDMSG]"));

    close(listen_fd);
    unlink(path);
    rmdir(directory);
}

static void test_tcp_connection_and_unsupported_command(void)
{
    uint16_t port = 0;
    int listen_fd = open_tcp_listener(&port);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);

    fake_42_t server = {.listen_fd = listen_fd};
    pthread_t thread;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, fake_42_server, &server));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_init("127.0.0.1", port));

    /* Invalid batches must be rejected without disturbing the connection. */
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_command_batch(NULL, 1));
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_command_batch((simulith_42_command_t[1]){{0}}, 0));

    simulith_42_context_t context;
    TEST_ASSERT_EQUAL_INT(0, simulith_42_request_state(&context));
    TEST_ASSERT_EQUAL_INT(1, context.valid);

    simulith_42_command_t unsupported = {
        .valid = 1,
        .type = SIMULITH_42_CMD_COUNT,
    };
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_command_batch(&unsupported, 1));
    unsupported.type = SIMULITH_42_CMD_WHEEL_TORQUE;
    unsupported.cmd.wheel.enable_mask = 1;
    TEST_ASSERT_EQUAL_INT(0, simulith_42_send_command_batch(&unsupported, 1));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_send_empty_commands());

    TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
    TEST_ASSERT_NOT_NULL(strstr(server.batch, "[ENDMSG]"));
    close(listen_fd);
}

static void test_tcp_retry_failure_uses_configured_delay(void)
{
    uint16_t port = 0;
    int listen_fd = open_tcp_listener(&port);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);
    close(listen_fd); /* Reserve an unused loopback port without an external dependency. */

    setenv("SIMULITH_42_RECONNECT_ATTEMPTS", "2", 1);
    setenv("SIMULITH_42_RECONNECT_DELAY_MS", "1", 1);
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("127.0.0.1", port));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_is_connected());

    /* Zero is normalized to one attempt, and an unset value uses the default. */
    setenv("SIMULITH_42_RECONNECT_ATTEMPTS", "0", 1);
    setenv("SIMULITH_42_RECONNECT_DELAY_MS", "0", 1);
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("127.0.0.1", port));
    unsetenv("SIMULITH_42_RECONNECT_ATTEMPTS");
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_init("127.0.0.1", port));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_is_connected());
}

static void test_binary_state_and_command_frames(void)
{
    setenv("FORTYTWO_IPC_MODE", "binary", 1);
    uint16_t port = 0;
    int listen_fd = open_tcp_listener(&port);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);
    fake_binary_42_t server = {.listen_fd = listen_fd};
    pthread_t thread;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, fake_binary_42_server, &server));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_init("127.0.0.1", port));

    simulith_42_context_t context;
    TEST_ASSERT_EQUAL_INT(0, simulith_42_request_state(&context));
    TEST_ASSERT_FLOAT_WITHIN(0.000001f, 12.5f, (float)context.sim_time);
    /* dyn_time must come from the wire's utc_civil_time field (42's
       absolute CivilTime), not sim_time (elapsed run time) -- these are
       deliberately set to very different values above to catch a
       regression back to the old dyn_time == sim_time conflation. */
    TEST_ASSERT_TRUE(fabs(context.dyn_time - 748177200.0) < 0.01);
    TEST_ASSERT_FLOAT_WITHIN(0.000001f, 6.0f, (float)context.pos_n[2]);
    const double expected_cwn[3][3] = {
        {0.125, -0.25, 0.375},
        {-0.5, 0.625, -0.75},
        {0.875, -1.0, 1.125},
    };
    TEST_ASSERT_EQUAL_MEMORY(expected_cwn, context.cwn, sizeof(expected_cwn));
    TEST_ASSERT_TRUE(fabs(context.mass - 42.25) < 1.0e-12);
    TEST_ASSERT_TRUE(fabs(context.cm[1] - 0.125) < 1.0e-12);
    TEST_ASSERT_TRUE(fabs(context.inertia[2][2] - 9.5) < 1.0e-12);
    TEST_ASSERT_EQUAL_INT(1, context.eclipse);
    TEST_ASSERT_TRUE(fabs(context.atmo_density - 1.25e-12) < 1.0e-20);

    simulith_42_command_t unsupported = {
        .type = SIMULITH_42_CMD_SET_MODE,
        .valid = 1,
    };
    TEST_ASSERT_EQUAL_INT(-1,
                          simulith_42_send_command_batch(&unsupported, 1));

    simulith_42_command_t commands[4] = {
        {
            .type = SIMULITH_42_CMD_WHEEL_TORQUE,
            .spacecraft_id = 0,
            .valid = 1,
            .cmd.wheel = {.torque = {1.25, 0.0, 0.0, 0.0}, .enable_mask = 1},
        },
        {
            .type = SIMULITH_42_CMD_MTB_TORQUE,
            .spacecraft_id = 0,
            .valid = 1,
            .cmd.mtb = {.dipole = {0.0, 2.5, 0.0}, .enable_mask = 2},
        },
        {
            .type = SIMULITH_42_CMD_THRUSTER,
            .spacecraft_id = 0,
            .valid = 1,
            .cmd.thruster = {
                .thrust = {3.0, 0.0, 0.0},
                .torque = {0.0, 0.0, 4.0},
                .enable_mask = 5,
            },
        },
        {.valid = 0},
    };
    TEST_ASSERT_EQUAL_INT(0, simulith_42_send_command_batch(commands, 4));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_send_empty_commands());
    TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
    TEST_ASSERT_EQUAL_UINT32(SHIRE_IPC_MAGIC, server.batch.header.magic);
    TEST_ASSERT_EQUAL_UINT32(SHIRE_IPC_COMMANDS_PAYLOAD_SIZE(3),
                             server.batch.header.payload_size);
    TEST_ASSERT_EQUAL_UINT32(3, server.batch.count);
    TEST_ASSERT_EQUAL_UINT32(SHIRE_IPC_CMD_WHEEL, server.batch.commands[0].type);
    TEST_ASSERT_FLOAT_WITHIN(0.000001f, 1.25f,
                             (float)server.batch.commands[0].values[0]);
    TEST_ASSERT_EQUAL_UINT32(SHIRE_IPC_CMD_MTB, server.batch.commands[1].type);
    TEST_ASSERT_EQUAL_UINT32(2, server.batch.commands[1].enable_mask);
    TEST_ASSERT_FLOAT_WITHIN(0.000001f, 2.5f,
                             (float)server.batch.commands[1].values[1]);
    TEST_ASSERT_EQUAL_UINT32(SHIRE_IPC_CMD_THRUSTER,
                             server.batch.commands[2].type);
    TEST_ASSERT_EQUAL_UINT32(5, server.batch.commands[2].enable_mask);
    TEST_ASSERT_FLOAT_WITHIN(0.000001f, 3.0f,
                             (float)server.batch.commands[2].values[0]);
    TEST_ASSERT_FLOAT_WITHIN(0.000001f, 4.0f,
                             (float)server.batch.commands[2].values[5]);
    TEST_ASSERT_EQUAL_UINT32(0, server.empty.count);
    TEST_ASSERT_EQUAL_UINT32(SHIRE_IPC_COMMANDS_PAYLOAD_SIZE(0),
                             server.empty.header.payload_size);
    close(listen_fd);
}

static void test_binary_protocol_rejects_bad_state_and_ack_frames(void)
{
    for (binary_fault_t fault = BINARY_BAD_STATE_HEADER;
         fault <= BINARY_BAD_EMPTY_ACK; ++fault)
    {
        setenv("FORTYTWO_IPC_MODE", "binary", 1);
        uint16_t port = 0;
        int listen_fd = open_tcp_listener(&port);
        TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);
        faulty_binary_42_t server = {.listen_fd = listen_fd, .fault = fault};
        pthread_t thread;
        TEST_ASSERT_EQUAL_INT(0, pthread_create(
                                      &thread, NULL, faulty_binary_42_server,
                                      &server));
        TEST_ASSERT_EQUAL_INT(0, simulith_42_init("127.0.0.1", port));

        simulith_42_context_t context;
        if (fault <= BINARY_TRUNCATED_STATE)
        {
            TEST_ASSERT_EQUAL_INT(-1, simulith_42_request_state(&context));
            TEST_ASSERT_EQUAL_INT(0, simulith_42_is_connected());
        }
        else
        {
            TEST_ASSERT_EQUAL_INT(0, simulith_42_request_state(&context));
            if (fault == BINARY_BAD_BATCH_ACK)
            {
                simulith_42_command_t command = {
                    .type = SIMULITH_42_CMD_WHEEL_TORQUE,
                    .valid = 1,
                    .cmd.wheel.enable_mask = 1,
                };
                TEST_ASSERT_EQUAL_INT(-1,
                                      simulith_42_send_command_batch(
                                          &command, 1));
            }
            else
            {
                TEST_ASSERT_EQUAL_INT(-1,
                                      simulith_42_send_empty_commands());
            }
            TEST_ASSERT_EQUAL_INT(0, simulith_42_is_connected());
        }
        TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
        simulith_42_cleanup();
        close(listen_fd);
    }
}

static void test_tcp_peer_disconnect_marks_connection_closed(void)
{
    uint16_t port = 0;
    int listen_fd = open_tcp_listener(&port);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);

    pthread_t thread;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, closing_42_server, &listen_fd));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_init("127.0.0.1", port));
    TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));

    simulith_42_context_t context;
    TEST_ASSERT_EQUAL_INT(-1, simulith_42_request_state(&context));
    TEST_ASSERT_EQUAL_INT(0, simulith_42_is_connected());
    close(listen_fd);
}

static void test_command_acknowledgement_eof_is_an_error(void)
{
    for (int empty = 0; empty < 2; empty++) {
        uint16_t port = 0;
        int listen_fd = open_tcp_listener(&port);
        TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listen_fd);
        pthread_t thread;
        TEST_ASSERT_EQUAL_INT(0, pthread_create(
            &thread, NULL, close_before_command_ack_server, &listen_fd));
        TEST_ASSERT_EQUAL_INT(0, simulith_42_init("127.0.0.1", port));
        simulith_42_context_t context;
        TEST_ASSERT_EQUAL_INT(0, simulith_42_request_state(&context));

        if (empty) {
            TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_empty_commands());
        } else {
            simulith_42_command_t command = {
                .type = SIMULITH_42_CMD_WHEEL_TORQUE,
                .valid = 1,
                .cmd.wheel.enable_mask = 1,
            };
            TEST_ASSERT_EQUAL_INT(-1, simulith_42_send_command_batch(&command, 1));
        }
        TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
        simulith_42_cleanup();
        close(listen_fd);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_state_fields_and_eclipse);
    RUN_TEST(test_calendar_epoch_and_leap_centuries);
    RUN_TEST(test_truncated_time_line_is_rejected);
    RUN_TEST(test_unconnected_and_invalid_connections);
    RUN_TEST(test_unix_connection_state_and_commands);
    RUN_TEST(test_tcp_connection_and_unsupported_command);
    RUN_TEST(test_tcp_retry_failure_uses_configured_delay);
    RUN_TEST(test_binary_state_and_command_frames);
    RUN_TEST(test_binary_protocol_rejects_bad_state_and_ack_frames);
    RUN_TEST(test_tcp_peer_disconnect_marks_connection_closed);
    RUN_TEST(test_command_acknowledgement_eof_is_an_error);
    return UNITY_END();
}
