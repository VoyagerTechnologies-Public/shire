"""BPNode tables for one vehicle of a constellation, planned from the constellation's links.

Each link becomes a UDP convergence layer contact on the vehicle's loopback, with a port pair of its own. The
crosslink flight application is the other end of those ports: it carries the bundles over the crosslink radio to the
neighbor. A vehicle reaches vehicles that are not its neighbors through the neighbor on the shortest path, so a leaf
sends bundles for the other leaf to the relay. The tables are rendered into the vehicle's build copy of the mission
definitions, which cFE prefers to the BPNode application's own default tables.
"""
from __future__ import annotations

from collections import deque
from pathlib import Path

from jinja2 import Environment, FileSystemLoader

from shire_provenance import ROOT

# BPLib limits, from cfs/apps/bplib/inc/bplib_cfg.h: contacts per node, and destination patterns per contact.
MAX_CONTACTS = 3
MAX_CONTACT_DESTINATIONS = 3
# Crosslink network, which joins the vehicles' simulators (each Director). BPNode's contacts themselves stay on the
# vehicle's loopback, and its UDP convergence layer takes IP addresses only.
CROSSLINK_SUBNET = "10.77.0.0/24"
CROSSLINK_FIRST_HOST = 10
UDP_PORT_BASE = 4600
MAX_VEHICLES = 16
TABLE_TEMPLATES = ("bpnode_contacts.c", "bpnode_channel.c", "bpnode_adup.c")
LOOPBACK = "127.0.0.1"
# Placeholder node numbers for contact slots that are never set up. They only have to be valid and unused.
UNUSED_SLOT_NODES = (4294960001, 4294960002, 4294960003)


def crosslink_address(index: int) -> str:
    """The fixed crosslink network address of the vehicle at this position in the constellation."""
    if not 0 <= index < MAX_VEHICLES:
        raise ValueError(f"vehicle index {index} is outside [0, {MAX_VEHICLES})")
    return f"{CROSSLINK_SUBNET.rsplit('.', 1)[0]}.{CROSSLINK_FIRST_HOST + index}"


def udp_port(source_index: int, destination_index: int) -> int:
    """The port the destination listens on for bundles from the source. Unique for each directed pair."""
    return UDP_PORT_BASE + source_index * MAX_VEHICLES + destination_index


def _neighbors(vehicle_ids: list[str], links: list[dict]) -> dict[str, list[str]]:
    adjacent = {v: [] for v in vehicle_ids}
    for link in links:
        a, b = link["endpoints"]
        adjacent[a].append(b)
        adjacent[b].append(a)
    order = {v: i for i, v in enumerate(vehicle_ids)}
    return {v: sorted(n, key=order.__getitem__) for v, n in adjacent.items()}


def first_hops(vehicle_ids: list[str], links: list[dict], source: str) -> dict[str, str]:
    """For every other vehicle, the neighbor of `source` on a shortest path to it (ties go to the earlier vehicle)."""
    adjacent = _neighbors(vehicle_ids, links)
    hop = {}
    queue = deque()
    for neighbor in adjacent[source]:
        hop[neighbor] = neighbor
        queue.append(neighbor)
    while queue:
        current = queue.popleft()
        for neighbor in adjacent[current]:
            if neighbor != source and neighbor not in hop:
                hop[neighbor] = hop[current]
                queue.append(neighbor)
    return hop


def plan_vehicle_tables(constellation: dict, vehicle_id: str) -> dict | None:
    """What the BPNode tables of one vehicle contain, or None when the vehicle has no links.
    Raises ValueError when BPLib's limits would be exceeded."""
    vehicles = constellation["vehicles"]
    ids = [v["id"] for v in vehicles]
    by_id = {v["id"]: v for v in vehicles}
    index = {v: i for i, v in enumerate(ids)}
    links = constellation.get("links") or []
    hops = first_hops(ids, links, vehicle_id)
    if not hops:
        return None
    neighbors = _neighbors(ids, links)[vehicle_id]
    if len(neighbors) > MAX_CONTACTS:
        raise ValueError(f"vehicle {vehicle_id!r} has {len(neighbors)} crosslinks but BPNode supports at most "
                         f"{MAX_CONTACTS} contacts")
    contacts = []
    for neighbor in neighbors:
        reached = [by_id[v]["node_id"] for v in ids if hops.get(v) == neighbor]
        if len(reached) > MAX_CONTACT_DESTINATIONS:
            raise ValueError(f"vehicle {vehicle_id!r} reaches {len(reached)} vehicles through {neighbor!r} but a "
                             f"BPNode contact lists at most {MAX_CONTACT_DESTINATIONS} destinations")
        contacts.append({
            "neighbor": neighbor,
            "neighbor_node": by_id[neighbor]["node_id"],
            "destination_nodes": reached,
            "out_address": LOOPBACK,
            "in_port": udp_port(index[neighbor], index[vehicle_id]),
            "out_port": udp_port(index[vehicle_id], index[neighbor]),
        })
    target = by_id[vehicle_id].get("bundles_to")
    if target is not None and target not in hops:
        raise ValueError(f"vehicle {vehicle_id!r} bundles_to {target!r}, which no chain of links reaches")
    return {
        "vehicle": vehicle_id,
        "node_id": by_id[vehicle_id]["node_id"],
        "contacts": contacts,
        "unused_slots": list(UNUSED_SLOT_NODES[len(contacts):MAX_CONTACTS]),
        "source": ({"destination": target, "destination_node": by_id[target]["node_id"]} if target else None),
    }


def render_tables(plan: dict, template_dir: Path | None = None) -> dict[str, str]:
    """The source of each BPNode table the plan changes, by file name."""
    environment = Environment(loader=FileSystemLoader(str(template_dir or ROOT / "cfg" / "dtn")), keep_trailing_newline=True)
    return {name: environment.get_template(f"{name}.j2").render(**plan) for name in TABLE_TEMPLATES}
