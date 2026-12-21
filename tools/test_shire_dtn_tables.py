"""BPNode tables planned from a constellation's links: routes, addresses, ports, limits and rendered C."""
import unittest

from shire_dtn_config import render_dtn_cmake
from shire_dtn_tables import (CROSSLINK_SUBNET, MAX_CONTACTS, crosslink_address, first_hops, plan_vehicle_tables,
                              render_tables, udp_port)


def constellation(ids, links, bundles_to=None):
    bundles_to = bundles_to or {}
    return {
        "vehicles": [{"id": v, "node_id": 100 + i, "bundles_to": bundles_to.get(v)} for i, v in enumerate(ids)],
        "links": [{"endpoints": list(pair)} for pair in links],
    }


# leaf-1 -- relay -- leaf-2
STAR = constellation(["leaf-1", "relay", "leaf-2"], [("leaf-1", "relay"), ("relay", "leaf-2")], {"leaf-1": "leaf-2"})


class RouteTests(unittest.TestCase):
    def test_a_leaf_reaches_the_other_leaf_through_the_relay(self):
        self.assertEqual(first_hops(["leaf-1", "relay", "leaf-2"], STAR["links"], "leaf-1"),
                         {"relay": "relay", "leaf-2": "relay"})

    def test_ties_go_to_the_earlier_vehicle(self):
        square = [{"endpoints": ["a", "b"]}, {"endpoints": ["a", "c"]}, {"endpoints": ["b", "d"]}, {"endpoints": ["c", "d"]}]
        self.assertEqual(first_hops(["a", "b", "c", "d"], square, "a")["d"], "b")

    def test_unlinked_vehicles_are_unreachable(self):
        self.assertEqual(first_hops(["a", "b", "c"], [{"endpoints": ["a", "b"]}], "a"), {"b": "b"})


class PlanTests(unittest.TestCase):
    def test_leaf_has_one_contact_that_carries_both_other_nodes(self):
        plan = plan_vehicle_tables(STAR, "leaf-1")
        self.assertEqual(len(plan["contacts"]), 1)
        self.assertEqual(plan["contacts"][0]["destination_nodes"], [101, 102])
        self.assertEqual(plan["contacts"][0]["out_address"], "127.0.0.1")
        self.assertEqual(plan["source"], {"destination": "leaf-2", "destination_node": 102})
        self.assertEqual(len(plan["unused_slots"]), MAX_CONTACTS - 1)

    def test_relay_has_a_contact_for_each_leaf(self):
        plan = plan_vehicle_tables(STAR, "relay")
        self.assertEqual([c["neighbor"] for c in plan["contacts"]], ["leaf-1", "leaf-2"])
        self.assertEqual([c["destination_nodes"] for c in plan["contacts"]], [[100], [102]])
        self.assertIsNone(plan["source"])

    def test_a_vehicles_ports_mirror_its_neighbors(self):
        leaf = plan_vehicle_tables(STAR, "leaf-1")["contacts"][0]
        relay = plan_vehicle_tables(STAR, "relay")["contacts"][0]
        self.assertEqual(leaf["out_port"], relay["in_port"])
        self.assertEqual(leaf["in_port"], relay["out_port"])

    def test_every_directed_pair_has_its_own_port(self):
        ports = {udp_port(a, b) for a in range(16) for b in range(16) if a != b}
        self.assertEqual(len(ports), 16 * 15)

    def test_addresses_are_distinct_and_in_the_subnet(self):
        addresses = {crosslink_address(i) for i in range(16)}
        self.assertEqual(len(addresses), 16)
        self.assertTrue(all(a.startswith(CROSSLINK_SUBNET.rsplit(".", 1)[0] + ".") for a in addresses))
        with self.assertRaises(ValueError):
            crosslink_address(16)

    def test_a_vehicle_without_links_has_no_tables(self):
        self.assertIsNone(plan_vehicle_tables(constellation(["solo"], []), "solo"))

    def test_too_many_crosslinks_are_rejected(self):
        hub = constellation(["hub", "a", "b", "c", "d"], [("hub", v) for v in "abcd"])
        with self.assertRaisesRegex(ValueError, "at most 3 contacts"):
            plan_vehicle_tables(hub, "hub")

    def test_too_many_destinations_behind_one_neighbor_are_rejected(self):
        chain = constellation(["a", "b", "c", "d", "e"], [("a", "b"), ("b", "c"), ("c", "d"), ("d", "e")])
        with self.assertRaisesRegex(ValueError, "at most 3 destinations"):
            plan_vehicle_tables(chain, "a")

    def test_bundles_to_an_unreachable_vehicle_is_rejected(self):
        split = constellation(["a", "b", "c"], [("a", "b")], {"a": "c"})
        with self.assertRaisesRegex(ValueError, "no chain of links"):
            plan_vehicle_tables(split, "a")


class RenderTests(unittest.TestCase):
    def test_contacts_name_neighbors_ports_and_nodes(self):
        text = render_tables(plan_vehicle_tables(STAR, "relay"))["bpnode_contacts.c"]
        for expected in ('.ClaOutAddr          = "127.0.0.1"', ".ClaInPort           = 4601", ".MinNode      = 102",
                         "BPLib_UDP_CLA", "BPLib_SB_CLA", "bpnode_contacts.tbl"):
            self.assertIn(expected, text)
        self.assertEqual(text.count("BPLib_UDP_CLA"), 2)
        self.assertEqual(text.count("BPLib_SB_CLA"), 1)

    def test_the_source_vehicle_wraps_housekeeping_to_its_destination(self):
        tables = render_tables(plan_vehicle_tables(STAR, "leaf-1"))
        self.assertIn(".AddAutomatically       = true,", tables["bpnode_channel.c"])
        self.assertIn(".Node           = 102,", tables["bpnode_channel.c"])
        self.assertIn("CFE_ES_HK_TLM_MID", tables["bpnode_adup.c"])

    def test_other_vehicles_keep_the_default_channel_behavior(self):
        tables = render_tables(plan_vehicle_tables(STAR, "relay"))
        self.assertNotIn("true,\n            .AduWrapping            = true", tables["bpnode_channel.c"])
        self.assertIn("BPLIB_LOCAL_EID_NODE_NUM", tables["bpnode_channel.c"])
        self.assertNotIn("CFE_ES_HK_TLM_MID", tables["bpnode_adup.c"])

    def test_autostart_is_a_compile_definition_only_with_crosslinks(self):
        self.assertNotIn("BPNODE_AUTOSTART_CONTACTS", render_dtn_cmake({"node_id": 7}))
        self.assertIn("BPNODE_AUTOSTART_CONTACTS", render_dtn_cmake({"node_id": 7}, autostart_contacts=True))


if __name__ == "__main__":
    unittest.main()
