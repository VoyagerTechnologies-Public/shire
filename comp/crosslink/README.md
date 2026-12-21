# SHIRE Component Crosslink

The crosslink component is a vehicle to vehicle radio.
It carries Bundle Protocol bundles between the flight software of two vehicles in a constellation, over links that have a range, a light time delay, a line of sight, and scripted disruptions.

It was made from the component mold and keeps the mold's layout.
Unlike the Demo it has no command line interface, and its simulator talks to the simulators of other vehicles as well as to its own flight software.

## How it fits together

```mermaid
flowchart LR
    BPNODE[BPNode contact] <-->|UDP on the vehicle's loopback| APP[crosslink app]
    APP <-->|UART exchange| SIM[crosslink simulator in the Director]
    SIM <-->|UDP on the crosslink network| PEER[neighbor's simulator]
```

* **BPNode** has one UDP convergence layer contact for each neighbor, with a pair of loopback ports.
  The generated contacts table gives the ports, and the application sends each bundle to the neighbor on the shortest path.
* **The flight application** (`src/`) listens on the port BPNode sends to and sends to the port BPNode listens on, and moves one frame at a time between those sockets and the radio.
  The scheduler runs it with `CROSSLINK_PUMP_MID` at 10 Hz.
  It also starts and stops BPNode's contact for a link as the radio reports the link up or down, so BPNode holds bundles during an outage and sends them when the link returns.
* **The simulator** (`sim/`) decides what each link does with each frame, from both vehicles' positions at the same simulated time, and passes it to the neighbor's simulator with a delivery time.

## Device protocol

One request and one response, framed the same way (`shared/crosslink_device.h`):

* byte 0 and 1, header, 0xC0 0xFF
* byte 2, command, 1 for exchange
* byte 3, link, the link to transmit on in a request, or the link the frame arrived on in a response (0xFF for none)
* byte 4, up mask, in a response one bit for each link that is up
* byte 5 and 6, payload length, big endian, at most 2048
* the payload
* the trailer, 0xFE 0xFE

A request with a payload transmits it on the link.
Every response carries at most one frame that has come due, so the flight software repeats the request with no payload until it gets an empty one.

## Link model

`sim/crosslink_link.c` holds the pure model, which is unit tested without sockets:

* range limit, and light time delay from range (never less than one tick), or a fixed delay
* line of sight past the orbited body, a sphere centered on the inertial frame's origin
* scripted outage, extra loss and extra delay windows, and a seeded loss generator for each direction of a link
* a queue that holds frames until their delivery time

## Determinism

Each simulator sends its position for a tick to its neighbors and waits for theirs for the same tick, so both ends evaluate a link from the same pair of positions.
A frame carries a delivery time in simulated time, at least one tick after it was sent.
Wall clock speed therefore does not change when a frame is delivered, and the logs of both ends agree on when a link went down and why.

The bundles themselves are made and consumed by BPNode's own threads, so the tick that each frame is first offered to the radio can shift between runs.
Compare settled counters, not exact times.

## Configuration

The orchestrator derives this component's settings for each vehicle from the constellation's links (`tools/shire_crosslink_config.py`) and renders them into `shared/device_cfg.h` with `support/device_config.j2`.
A spacecraft file may set anything else (`ms_timeout`, `peer_port`), and a constellation vehicle's `overrides` win over both.
With no links the component starts and idles.

## Backdoors

The simulator accepts these simulation only controls (`CROSSLINK_BD_*` in `sim/crosslink_sim.h`): force an outage on one link or all, set a link's loss in parts per million, set its delay in milliseconds, and reset.

## Logs

The simulator prints a `CROSSLINK_LINK {...}` line whenever a link goes up or down, with the time, the vehicle and neighbor indices, the reason (`clear`, `range`, `occluded`, `outage`), and the range.
The flight application reports `CROSSLINK_APP` events for link changes, and housekeeping with the frame counters and the up mask.

## Tests

* `test-sim/test_crosslink_link.c` tests the link model.
* `test-sim/test_crosslink_sim.c` compiles the simulator with a fixed configuration, plays the neighbor over UDP, and drives the simulated UART like the flight software.
* `test-fsw/` has the cFE unit tests of the application and the device framing, built with the fixed configuration in `crosslink_test_cfg.h`.
