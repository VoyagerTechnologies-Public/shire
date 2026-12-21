"""The crosslink component's settings, derived from a constellation's links, and the header they render into."""
import unittest
from pathlib import Path

import yaml
from jinja2 import Environment, FileSystemLoader

from shire_config import ConfigError, apply_vehicle, load_mission, select_vehicle
from shire_crosslink_config import BODY_RADIUS_M, MAX_DISRUPTIONS_PER_LINK, OPEN_ENDED_NS, PEER_PORT, crosslink_config
from shire_dtn_tables import crosslink_address, plan_vehicle_tables

ROOT = Path(__file__).resolve().parent.parent


def constellation(links, ids=("a", "b", "c")):
    return {
        "vehicles": [{"id": v, "node_id": 100 + i, "bundles_to": None} for i, v in enumerate(ids)],
        "links": links,
    }


def link(a, b, **settings):
    base = {"name": f"{a}-{b}", "endpoints": [a, b], "max_range_km": 5000.0, "delay": {"mode": "range"},
            "drop_ppm": 0, "seeds": {f"{a}_to_{b}": 11, f"{b}_to_{a}": 22}, "disruptions": []}
    base.update(settings)
    return base


class DerivationTests(unittest.TestCase):
    def test_a_vehicle_without_links_has_no_crosslink_settings(self):
        self.assertIsNone(crosslink_config(constellation([]), "a"))

    def test_each_link_names_the_neighbor_its_simulator_and_the_bpnode_ports(self):
        group = constellation([link("a", "b"), link("b", "c")])
        config = crosslink_config(group, "b", "LUNA")
        self.assertEqual(config["vehicle_index"], 1)
        self.assertEqual(config["peer_port"], PEER_PORT)
        self.assertEqual(config["body_radius_m"], BODY_RADIUS_M["LUNA"])
        self.assertEqual([l["peer"] for l in config["links"]], ["a", "c"])
        self.assertEqual([l["peer_address"] for l in config["links"]], [crosslink_address(0), crosslink_address(2)])
        # The ports are the ones BPNode's contacts use, so the flight app and BPNode meet on them.
        contacts = plan_vehicle_tables(group, "b")["contacts"]
        self.assertEqual([(l["bpnode_in_port"], l["bpnode_out_port"]) for l in config["links"]],
                         [(c["in_port"], c["out_port"]) for c in contacts])

    def test_each_direction_gets_its_own_seed(self):
        group = constellation([link("a", "b")])
        self.assertEqual(crosslink_config(group, "a")["links"][0]["seed"], 11)
        self.assertEqual(crosslink_config(group, "b")["links"][0]["seed"], 22)

    def test_range_and_fixed_delays_and_loss_carry_over(self):
        group = constellation([link("a", "b", max_range_km=12000.0, delay={"mode": "fixed", "ms": 250}, drop_ppm=300)])
        entry = crosslink_config(group, "a")["links"][0]
        self.assertEqual(entry["max_range_m"], 12000000.0)
        self.assertEqual(entry["fixed_delay_ns"], 250_000_000)
        self.assertEqual(entry["drop_ppm"], 300)
        self.assertEqual(crosslink_config(constellation([link("a", "b")]), "a")["links"][0]["fixed_delay_ns"], 0)

    def test_disruptions_become_nanosecond_windows_and_open_ended_ones_never_end(self):
        group = constellation([link("a", "b", disruptions=[
            {"type": "outage", "at_s": 300, "until_s": 420},
            {"type": "drop", "at_s": 10.5, "until_s": 20, "drop_ppm": 5000},
            {"type": "delay", "at_s": 600, "until_s": None, "delay_ms": 40}])])
        outage, drop, delay = crosslink_config(group, "a")["links"][0]["disruptions"]
        self.assertEqual(outage, {"type": 0, "start_ns": 300_000_000_000, "end_ns": 420_000_000_000, "drop_ppm": 0, "delay_ns": 0})
        self.assertEqual((drop["type"], drop["start_ns"], drop["drop_ppm"]), (1, 10_500_000_000, 5000))
        self.assertEqual((delay["type"], delay["end_ns"], delay["delay_ns"]), (2, OPEN_ENDED_NS, 40_000_000))

    def test_too_many_disruptions_are_rejected(self):
        many = [{"type": "outage", "at_s": i * 10, "until_s": i * 10 + 5} for i in range(MAX_DISRUPTIONS_PER_LINK + 1)]
        with self.assertRaisesRegex(ValueError, "holds at most"):
            crosslink_config(constellation([link("a", "b", disruptions=many)]), "a")

    def test_an_unknown_body_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "no known radius"):
            crosslink_config(constellation([link("a", "b")]), "a", "MARS")


class ApplyVehicleTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mission = load_mission("lunar-relay")
        cls.constellation = cls.mission.load_constellation("crosslink-demo")
        _, _, cls.ic = cls.mission.load_initial_conditions(cls.constellation["initial_conditions"])

    def specialize(self, vehicle_id, **extra):
        vehicle = dict(select_vehicle(self.constellation, vehicle_id), **extra)
        return apply_vehicle(self.mission.load_spacecraft(vehicle["spacecraft"]), self.ic, vehicle, self.constellation)[0]

    def test_a_vehicle_gets_links_and_the_radius_of_the_orbited_body(self):
        config = self.specialize("relay")["crosslink"]
        self.assertEqual([l["peer"] for l in config["links"]], ["leaf-1", "leaf-2"])
        self.assertEqual(config["body_radius_m"], BODY_RADIUS_M["LUNA"])

    def test_the_vehicles_overrides_win_over_the_derived_links(self):
        config = self.specialize("relay", overrides={"crosslink": {"ms_timeout": 5, "peer_port": 6000}})["crosslink"]
        self.assertEqual((config["ms_timeout"], config["peer_port"]), (5, 6000))

    def test_without_the_constellation_nothing_is_derived(self):
        vehicle = select_vehicle(self.constellation, "relay")
        specialized, _ = apply_vehicle(self.mission.load_spacecraft("relay"), self.ic, vehicle)
        self.assertNotIn("links", specialized.get("crosslink") or {})

    def test_a_spacecraft_without_the_component_is_left_alone(self):
        spacecraft = self.mission.load_spacecraft("relay")
        spacecraft["components"] = [c for c in spacecraft["components"] if c["name"] != "crosslink"]
        vehicle = select_vehicle(self.constellation, "relay")
        specialized, _ = apply_vehicle(spacecraft, self.ic, vehicle, self.constellation)
        self.assertNotIn("crosslink", specialized)

    def test_a_derivation_error_names_the_vehicle(self):
        broken = {**self.constellation, "links": [dict(l, disruptions=[
            {"type": "outage", "at_s": i, "until_s": i + 0.5} for i in range(MAX_DISRUPTIONS_PER_LINK + 1)])
            for l in self.constellation["links"]]}
        vehicle = select_vehicle(broken, "relay")
        with self.assertRaisesRegex(ConfigError, "Vehicle 'relay'"):
            apply_vehicle(self.mission.load_spacecraft("relay"), self.ic, vehicle, broken)


class HeaderTests(unittest.TestCase):
    def render(self, **settings):
        fallback = yaml.safe_load((ROOT / "comp/crosslink/support/device_config.yaml").read_text())["crosslink"]
        environment = Environment(loader=FileSystemLoader(str(ROOT / "comp/crosslink/support")))
        return environment.get_template("device_config.j2").render(config={**fallback, **settings})

    def test_with_no_links_the_table_still_has_a_row(self):
        text = self.render()
        self.assertIn("#define CROSSLINK_CFG_NUM_LINKS     0", text)
        self.assertIn("{ 0 } \\", text)

    def test_links_and_disruptions_render_as_initializers(self):
        config = crosslink_config(constellation([link("a", "b", disruptions=[{"type": "outage", "at_s": 1, "until_s": 2}])]),
                                  "a", "LUNA")
        text = self.render(**config)
        self.assertIn("#define CROSSLINK_CFG_NUM_LINKS     1", text)
        self.assertIn('"10.77.0.11"', text)
        self.assertIn("5000000.0, 0ULL, 0U, 11U, 1U", text)
        self.assertIn("{ 0, 1000000000ULL, 2000000000ULL, 0U, 0ULL }", text)

    def test_a_link_without_disruptions_gets_a_placeholder(self):
        text = self.render(**crosslink_config(constellation([link("a", "b")]), "a"))
        self.assertIn("{ 0 }, \\", text)


if __name__ == "__main__":
    unittest.main()
