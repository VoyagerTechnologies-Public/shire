"""The crosslink component's settings for one vehicle of a constellation, derived from the constellation's links.

The component is a UART radio between BPNode and the neighbors' simulators. Each link becomes one entry that names the
neighbor's simulator on the crosslink network, the loopback ports of the BPNode contact that rides on it, and the
link model: range, delay, loss, a seed for this direction, and the scripted disruptions.
"""
from __future__ import annotations

from shire_dtn_tables import MAX_CONTACTS, crosslink_address, plan_vehicle_tables

# Mean radii of the bodies a constellation can orbit, as 42 uses them (World[EARTH].rad, and the Moon's radius).
BODY_RADIUS_M = {"EARTH": 6.378145e6, "LUNA": 1.738e6}
# Every simulator listens here, on its own address on the crosslink network.
PEER_PORT = 5600
MAX_DISRUPTIONS_PER_LINK = 8
OPEN_ENDED_NS = 2**64 - 1
DISRUPTION_CODES = {"outage": 0, "drop": 1, "delay": 2}


def _ns(seconds: float) -> int:
    return int(round(seconds * 1e9))


def _disruption(entry: dict) -> dict:
    return {
        "type": DISRUPTION_CODES[entry["type"]],
        "start_ns": _ns(entry["at_s"]),
        "end_ns": OPEN_ENDED_NS if entry["until_s"] is None else _ns(entry["until_s"]),
        "drop_ppm": entry.get("drop_ppm", 0),
        "delay_ns": entry.get("delay_ms", 0) * 1_000_000,
    }


def crosslink_config(constellation: dict, vehicle_id: str, center: str = "EARTH") -> dict | None:
    """Settings for the crosslink component of `vehicle_id`, or None when it has no links.
    Raises ValueError for something the component cannot carry."""
    plan = plan_vehicle_tables(constellation, vehicle_id)
    if plan is None:
        return None
    if center not in BODY_RADIUS_M:
        raise ValueError(f"orbit center '{center}' has no known radius; known: {', '.join(BODY_RADIUS_M)}")
    ids = [v["id"] for v in constellation["vehicles"]]
    by_pair = {frozenset(link["endpoints"]): link for link in constellation["links"]}

    links = []
    for contact in plan["contacts"]:
        neighbor = contact["neighbor"]
        link = by_pair[frozenset((vehicle_id, neighbor))]
        disruptions = [_disruption(d) for d in link["disruptions"]]
        if len(disruptions) > MAX_DISRUPTIONS_PER_LINK:
            raise ValueError(f"link '{link['name']}' has {len(disruptions)} disruptions but the crosslink component "
                             f"holds at most {MAX_DISRUPTIONS_PER_LINK}")
        links.append({
            "peer": neighbor,
            "peer_index": ids.index(neighbor),
            "peer_address": crosslink_address(ids.index(neighbor)),
            "bpnode_in_port": contact["in_port"],
            "bpnode_out_port": contact["out_port"],
            "max_range_m": link["max_range_km"] * 1000.0,
            "fixed_delay_ns": link["delay"].get("ms", 0) * 1_000_000 if link["delay"]["mode"] == "fixed" else 0,
            "drop_ppm": link["drop_ppm"],
            "seed": link["seeds"][f"{vehicle_id}_to_{neighbor}"],
            "disruptions": disruptions,
        })
    assert len(links) <= MAX_CONTACTS
    return {
        "vehicle_index": ids.index(vehicle_id),
        "body_radius_m": BODY_RADIUS_M[center],
        "peer_port": PEER_PORT,
        "links": links,
    }
