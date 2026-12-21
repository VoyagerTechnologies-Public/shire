/*
 * Fixed configuration for the crosslink simulator tests, in place of the device_cfg.h that the orchestrator renders
 * for a build. One link, to a neighbor that the tests play from 127.0.0.2, with an outage from 100 s to 200 s.
 */
#ifndef CROSSLINK_TEST_CFG_H
#define CROSSLINK_TEST_CFG_H

#define CROSSLINK_CFG 1
#define CROSSLINK_CFG_STRING        "/dev/usart_19"
#define CROSSLINK_CFG_HANDLE        19
#define CROSSLINK_CFG_BAUDRATE_HZ   115200
#define CROSSLINK_CFG_MS_TIMEOUT    250
#define CROSSLINK_CFG_VEHICLE_INDEX 0
#define CROSSLINK_CFG_BODY_RADIUS_M 1738000.0
#define CROSSLINK_CFG_PEER_PORT     5671
#define CROSSLINK_SIM_PEER_WAIT_MS  60
#define CROSSLINK_CFG_NUM_LINKS     1
#define CROSSLINK_CFG_LINKS { \
    { 1, "127.0.0.2", 4601, 4616, 12000000.0, 0ULL, 0U, 5U, 1U, { \
        { 0, 100000000000ULL, 200000000000ULL, 0U, 0ULL }, \
    } }, \
}

#endif /* CROSSLINK_TEST_CFG_H */
