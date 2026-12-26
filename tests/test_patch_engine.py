"""Exercise the channel planner and partial-failure recovery without a live server."""

from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "routing"))
import patch_engine as engine


SURROUND = ("FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR")
STEREO = SURROUND[:2]


def endpoint(node, channels, direction="in"):
    result = [{"id": node, "type": "Node", "info": {"props": {
        "node.name": f"node{node}", "object.serial": node + 1000}}}]
    for i, ch in enumerate(channels):
        props = {"node.id": node, "port.direction": direction,
                 "port.name": direction + "_" + ch, "object.serial": node * 1000 + i}
        if ch in ("video", "midi"):
            props["format.dsp"] = ch
        else:
            props["audio.channel"] = ch
        result.append({"id": node * 10 + i, "type": "Port", "info": {"props": props}})
    return result


def link(a, b):
    return {"type": "Link", "info": {"output-port-id": a, "input-port-id": b, "state": "active"}}


def plan(source, target, media="audio"):
    objects = endpoint(1, source, "out") + endpoint(2, target)
    return engine._desired(engine._Graph(objects), 1, 2, media)


class ChannelMapping(unittest.TestCase):
    def test_named_roles_not_port_order(self):
        for source in [STEREO, SURROUND[:6], SURROUND[:4] + ("SL", "SR"), SURROUND]:
            self.assertEqual(plan(source, SURROUND[::-1]),
                             {(10 + i, 27 - SURROUND.index(c)) for i, c in enumerate(source)})

    def test_both_51_layouts(self):
        self.assertEqual(plan(SURROUND[:6], SURROUND[:4] + ("SL", "SR")),
                         {(10 + i, 20 + i) for i in range(6)})

    def test_mono_center(self):
        self.assertEqual(plan(("MONO",), STEREO), {(10, 20), (10, 21)})
        self.assertEqual(plan(("MONO",), SURROUND), {(10, 22)})
        self.assertEqual(plan(("MONO",), ("MONO",)), {(10, 20)})

    def test_node_positions_resolve_unlabeled_ports(self):
        outputs = endpoint(1, tuple(f"AUX{i}" for i in range(6)), "out")
        outputs[0]["info"]["props"]["audio.position"] = "[ FL FR SL SR FC LFE ]"
        graph = engine._Graph(outputs + endpoint(2, SURROUND))
        self.assertEqual(engine._desired(graph, 1, 2, "audio"),
                         {(10, 20), (11, 21), (12, 26), (13, 27), (14, 22), (15, 23)})

    def test_downmix_required(self):
        for smaller in [("MONO",), STEREO, SURROUND[:6]]:
            self.assertIsNone(plan(SURROUND, smaller))
        self.assertIsNone(plan(STEREO, ("MONO",)))

    def test_video_and_controls(self):
        self.assertEqual(plan(("midi", "video"), ("video",), "video"), {(11, 20)})
        with self.assertRaises(RuntimeError):
            plan(("video",), STEREO, "video")
        with self.assertRaises(RuntimeError):
            plan(("video",), STEREO)
        with self.assertRaises(RuntimeError):
            plan(("video",), ("video", "video"), "video")

    def test_reject_duplicate_speaker(self):
        with self.assertRaises(RuntimeError):
            plan(("FL", "FL"), STEREO)


class Transactions(unittest.TestCase):
    def setUp(self):
        self.ports = endpoint(1, STEREO + ("midi",), "out") + endpoint(2, STEREO + ("midi",))
        self.ports.extend(endpoint(3, STEREO))
        self.ports.extend(endpoint(4, STEREO))
        self.links = {(10, 20), (11, 21), (12, 22), (10, 40), (11, 41)}
        self.failure = None
        self.enterContext(patch.object(engine, "_dump", self.dump))
        self.enterContext(patch.object(engine, "_link", self.change))
        self.enterContext(patch.object(engine.time, "sleep"))

    def dump(self):
        return engine._Graph(self.ports + [link(a, b) for a, b in self.links])

    def change(self, pair, connect):
        if connect:
            self.links.add(pair)
        else:
            self.links.remove(pair)
        if (pair, connect) == self.failure:
            # Simulate pw-link timing out even though the graph already changed.
            raise RuntimeError("Driver error")

    def test_add_and_move_keep_other_cables_and_midi(self):
        after = engine.edit(self.dump().objects, 1, 3, old=2)
        self.assertEqual(engine.connections(after), {(1, 3), (1, 4)})
        self.assertEqual(self.links, {(12, 22), (10, 30), (11, 31), (10, 40), (11, 41)})
        after = engine.edit(after, 1, 2)
        self.assertEqual(engine.connections(after), {(1, 2), (1, 3), (1, 4)})

    def test_delete_only_one_cable(self):
        after = engine.edit(self.dump().objects, 1, old=2)
        self.assertEqual(engine.connections(after), {(1, 4)})
        self.assertEqual(self.links, {(12, 22), (10, 40), (11, 41)})

    def test_restore_only_missing_channels(self):
        self.links.remove((10, 20))
        before = self.dump().objects
        self.assertIn((1, 2), engine.connections(before))
        self.assertFalse(engine.complete(before, 1, 2))
        after = engine.edit(before, 1, 2)
        self.assertTrue(engine.complete(after, 1, 2))
        with patch.object(engine, "_link") as change:
            engine.edit(after, 1, 2)
            change.assert_not_called()

    def test_roll_back_each_phase(self):
        initial = self.links.copy()
        for failure in [((11, 31), True), ((10, 20), False)]:
            self.failure = failure
            with self.assertRaisesRegex(RuntimeError, "Driver error"):
                engine.edit(self.dump().objects, 1, 3, old=2)
            self.assertEqual(self.links, initial)

    def test_detect_reused_port_id_before_edit(self):
        before = self.dump().objects
        self.ports = endpoint(1, STEREO, "out") + endpoint(2, STEREO)
        self.ports[1]["info"]["props"]["object.serial"] += 20000
        with self.assertRaisesRegex(RuntimeError, "Ports changed"):
            engine.edit(before, 1, old=2)

    def test_cleanup_checks_helper_identity(self):
        props = self.ports[0]["info"]["props"]
        props["node.name"] = "matrix_patch_608_912_in"
        with patch.object(engine, "_run") as run:
            self.assertFalse(engine.cleanup(self.dump().objects))
            run.assert_not_called()
            props.update({"matrix.patch.converter": True, "node.virtual": True})
            self.assertTrue(engine.cleanup(self.dump().objects))
            run.assert_called_once_with("pw-cli", "destroy", "1")

    def test_converter_layout_change_waits_for_all_channels(self):
        self.ports = (endpoint(1, SURROUND, "out") + endpoint(2, STEREO)
                      + endpoint(3, SURROUND) + endpoint(4, STEREO, "out"))
        for obj in self.ports:
            if obj["id"] in (3, 4):
                side = "in" if obj["id"] == 3 else "out"
                obj["info"]["props"].update({"node.name": f"matrix_patch_1001_1002_{side}",
                                             "matrix.patch.converter": True, "node.virtual": True})
        self.links = {(10 + i, 30 + i) for i in range(8)} | {(40, 20), (41, 21)}
        self.assertEqual(engine.connections(self.dump().objects), {(1, 2)})
        self.assertTrue(engine.complete(self.dump().objects, 1, 2))
        self.assertFalse(engine.cleanup(self.dump().objects))
        self.ports = [p for p in self.ports if p["id"] not in (16, 17)]
        self.links.difference_update({(16, 36), (17, 37)})
        self.ports[0]["info"]["props"]["audio.channels"] = 8
        self.assertFalse(engine.cleanup(self.dump().objects))
        self.ports[0]["info"]["props"]["audio.channels"] = 6
        with patch.object(engine, "_run") as run:
            self.assertTrue(engine.cleanup(self.dump().objects))
            run.assert_called_once()


if __name__ == "__main__":
    unittest.main()
