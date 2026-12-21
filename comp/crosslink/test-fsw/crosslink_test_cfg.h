/*
 * Fixed configuration for the crosslink flight software tests, in place of the device_cfg.h that the orchestrator
 * renders for a build. Two links, so the tests can tell one link's bit and socket from another's.
 */
#ifndef CROSSLINK_TEST_CFG_H
#define CROSSLINK_TEST_CFG_H

#define CROSSLINK_CFG 1
#define CROSSLINK_CFG_STRING        "/dev/usart_9"
#define CROSSLINK_CFG_HANDLE        9
#define CROSSLINK_CFG_BAUDRATE_HZ   115200
#define CROSSLINK_CFG_MS_TIMEOUT    5
#define CROSSLINK_CFG_VEHICLE_INDEX 1
#define CROSSLINK_CFG_BODY_RADIUS_M 1738000.0
#define CROSSLINK_CFG_PEER_PORT     5600
#define CROSSLINK_CFG_NUM_LINKS     2
#define CROSSLINK_CFG_LINKS { \
    { 0, "10.77.0.10", 4601, 4616, 12000000.0, 0ULL, 0U, 1U, 0U, { { 0 } } }, \
    { 2, "10.77.0.12", 4633, 4618, 12000000.0, 0ULL, 0U, 2U, 0U, { { 0 } } }, \
}

#endif /* CROSSLINK_TEST_CFG_H */
