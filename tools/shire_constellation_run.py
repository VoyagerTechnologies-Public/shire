"""Planning and compose rendering for a multi-vehicle constellation run.

Kept apart from shire-constellation.py (which builds images and drives Docker) so the plan and the compose file
can be tested without either.
"""
from __future__ import annotations

import json
import re
from pathlib import Path

from jinja2 import Environment, FileSystemLoader

from shire_dtn_tables import CROSSLINK_SUBNET, crosslink_address, first_hops
from shire_config import (CFG_DIR, MissionConfig, apply_vehicle, resolve_component_configs, select_vehicle)

TEMPLATE = "constellation-compose.j2"
GSW_BASE_PORT = 8090
GSW_PORT_STRIDE = 10


def vehicle_plan(mission: MissionConfig, constellation_name: str, scenario_name: str, trace_root: Path,
                 *, base_port: int = GSW_BASE_PORT, stride: int = GSW_PORT_STRIDE) -> tuple[dict, list[dict]]:
    """The constellation and, for each vehicle in order, what the compose file needs: its spacecraft type, host port,
    trace directory, and the radio link security its ground CryptoLib must match."""
    constellation = mission.load_constellation(constellation_name)
    scenario_cfg = mission.load_scenario(scenario_name)
    ic_request = constellation.get("initial_conditions") or scenario_cfg.get("initial_conditions")
    _, _, ic_cfg = mission.load_initial_conditions(ic_request)
    ground_stations = mission.ground_stations()
    plan = []
    for index, entry in enumerate(constellation["vehicles"]):
        vehicle = select_vehicle(constellation, entry["id"])
        spacecraft_cfg, vehicle_ic = apply_vehicle(mission.load_spacecraft(vehicle["spacecraft"]), ic_cfg, vehicle,
                                                  constellation)
        resolved = resolve_component_configs(mission.global_cfg, mission.mission_cfg, spacecraft_cfg, scenario_cfg,
                                             vehicle_ic, ground_stations=ground_stations)
        radio = resolved.get("radio", {})
        plan.append({
            "id": vehicle["id"],
            "index": index,
            "spacecraft": vehicle["spacecraft"],
            "role": vehicle["role"],
            "node_id": vehicle["node_id"],
            "crosslink_address": crosslink_address(index),
            "gsw_port": base_port + stride * index,
            "trace_dir": str(trace_root / vehicle["id"]),
            "uplink_encryption": radio.get("uplink_encryption", True) is not False,
            "downlink_encryption": radio.get("downlink_encryption", True) is not False,
        })
    return constellation, plan


def render_compose(mission_name: str, constellation_name: str, vehicles: list[dict], *, log_mode: str = "stdout",
                   has_links: bool = False, template_dir: Path = CFG_DIR) -> str:
    environment = Environment(loader=FileSystemLoader(str(template_dir)), keep_trailing_newline=True)
    return environment.get_template(TEMPLATE).render(
        mission=mission_name, constellation=constellation_name, vehicles=vehicles, log_mode=log_mode,
        crosslink_subnet=CROSSLINK_SUBNET if has_links else None)


# BPNode logs this event each time it sends its node counters (fork patch in cfs/apps/bpnode, event 157).
COUNTERS_EVENT = re.compile(r"BPNODE 157: Node counters: (.*)")
# Events that mean a bundle or a contact failed.
BUNDLE_FAILURES = ("Error ingressing bundle", "Failed to automatically start contact")


def bpnode_counters(log: str) -> dict | None:
    """The most recent node counters BPNode logged, as {name: value}, or None when it logged none."""
    found = COUNTERS_EVENT.findall(log)
    if not found:
        return None
    return {key: int(value) for key, value in (pair.split("=") for pair in found[-1].split())}


def bundle_problems(constellation: dict, logs: dict[str, str]) -> tuple[dict, list[str]]:
    """Whether the bundles each vehicle sources reached their destination, from the logged counters.

    A source must have accepted bundles for transmission, every vehicle on the way must have forwarded some, and the
    destination must have delivered some. Returns the counters seen for each vehicle and the problems found."""
    ids = [v["id"] for v in constellation["vehicles"]]
    links = constellation.get("links") or []
    counters = {v: bpnode_counters(logs.get(f"shire-fsw-{v}", "")) for v in ids}
    problems = []
    for v in ids:
        for failure in BUNDLE_FAILURES:
            count = logs.get(f"shire-fsw-{v}", "").count(failure)
            if count:
                problems.append(f"{v}: {count} x '{failure}'")
    for vehicle in constellation["vehicles"]:
        target = vehicle.get("bundles_to")
        if not target:
            continue
        path, current = [], vehicle["id"]
        while current != target:
            current = first_hops(ids, links, current)[target]
            path.append(current)
        checks = [(vehicle["id"], "generated", "accepted no bundles for transmission")]
        checks += [(hop, "forwarded", "forwarded no bundles") for hop in path[:-1]]
        checks += [(target, "delivered", "delivered no bundles")]
        for who, counter, message in checks:
            seen = counters[who]
            if seen is None:
                problems.append(f"{who}: BPNode logged no counters, so bundles from {vehicle['id']} to {target} cannot be confirmed")
            elif not seen.get(counter):
                problems.append(f"{who}: {message} on the way from {vehicle['id']} to {target}")
    return counters, problems


# Each crosslink simulator prints one of these when a link goes up or down.
LINK_EVENT = re.compile(r"^CROSSLINK_LINK (\{.*\})$", re.MULTILINE)
GAVE_UP = "gave up waiting for neighbor"


def link_events(director_log: str) -> list[dict]:
    """The link up and down events a Director's crosslink simulator logged, in order."""
    return [json.loads(match) for match in LINK_EVENT.findall(director_log)]


def link_problems(vehicle_ids: list[str], logs: dict[str, str]) -> tuple[dict, list[str]]:
    """The link events of every vehicle, and a problem for each simulator that gave up on a neighbor (a neighbor whose
    simulator never answered, so its links were treated as down without a model behind it)."""
    events, problems = {}, []
    for v in vehicle_ids:
        log = logs.get(f"shire-director-{v}", "")
        events[v] = link_events(log)
        if GAVE_UP in log:
            problems.append(f"{v}: the crosslink simulator gave up waiting for a neighbor")
    return events, problems
