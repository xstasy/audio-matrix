"""Policy tests with synthetic, disconnected PipeWire snapshots."""

import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "routing"))
import microphones
import patchbay as pb
import patch_engine
import restore_default_routes
import switch_outputs


def node(index, name, cls, serial=None, **props):
    props.update({"object.serial": serial or index, "node.name": name, "media.class": cls})
    return dict(id=index, type="PipeWire:Interface:Node", info={"props": props})


def port(node_id, direction, channel="FL"):
    props = {"node.id": node_id, "port.direction": direction, "audio.channel": channel,
             "port.name": ("output_" if direction == "out" else "playback_") + channel}
    return dict(id=node_id * 100 + int(direction == "in"), type="PipeWire:Interface:Port",
                info={"props": props})


def cable(src, dst):
    return dict(type="PipeWire:Interface:Link", info={
        "input-node-id": dst, "input-port-id": dst * 100 + 1,
        "output-node-id": src, "output-port-id": src * 100,
    })


def base():
    return [node(1, "spotify", "Stream/Output/Audio"), port(1, "out"),
            node(2, "bus_aux", "Audio/Sink"), port(2, "in"), port(2, "out"),
            node(3, "bus_media", "Audio/Sink"), port(3, "in"), port(3, "out"),
            node(4, "xaudioiv", "Audio/Sink"), port(4, "in"), cable(1, 4)]


def simulate(objects, source, target=None, old=None, media="audio"):
    updated = objects[:]
    if old is not None:
        updated.remove(cable(source, old))
    if target is not None:
        updated.append(cable(source, target))
    return updated


class Patchbay(unittest.TestCase):
    def setUp(self):
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(patch.object(pb, "SETTINGS", folder / "Nodes.json"))
        self.enterContext(patch.dict(os.environ, XDG_RUNTIME_DIR=str(folder)))
        self.config = folder / "matrix.conf"
        self.config.write_text('{"node.name":"voice_in","target.object":"alsa_input.usb"}')
        for module in (microphones, switch_outputs):
            self.enterContext(patch.object(module, "CONFIG", self.config))
        self.engine = self.enterContext(patch.object(patch_engine, "edit", side_effect=simulate))
        self.dump = self.enterContext(patch.object(pb, "dump", return_value=base()))
        self.run = self.enterContext(patch.object(pb.subprocess, "run"))

    def test_discovery_is_read_only_and_hides_processing(self):
        raw = base() + [
            node(5, "bus_game_stream_in", "Stream/Input/Audio"),
            node(6, "bus_aux_maxwell_out", "Stream/Output/Audio"),
            node(7, "matrix_meter_bus_aux", "Stream/Input/Audio"), cable(2, 7),
            node(8, "matrix_spatial_preview", "Stream/Output/Audio"),
            node(9, "voice_out", "Audio/Source"),
            node(10, "voice_in", "Stream/Input/Audio"), port(10, "out"), port(10, "in"),
            node(11, "kwin_wayland", "Stream/Output/Video"), port(11, "out"),
            node(12, "Discord", "Stream/Input/Video"), port(12, "in"), cable(11, 12),
            node(13, "MIDI", "Midi/Bridge"),
        ]
        self.dump.return_value = raw
        event = pb.refresh(pb.Reconciler())
        nodes = {n["node"]: n for n in event["nodes"]}
        self.assertEqual(len(nodes), 8)
        self.assertTrue(nodes["voice_in"]["input"])
        self.assertFalse(nodes["voice_in"]["output"])
        self.assertEqual(nodes["kwin_wayland"]["media"], "video")
        self.assertEqual(len(event["links"]), 2)
        self.engine.assert_not_called()
        self.run.assert_not_called()
        self.assertFalse(pb.SETTINGS.exists())

    def test_saved_move_overrides_default_without_removing_radio_feed(self):
        initial = pb.Graph(base() + [cable(1, 2)])
        pb.apply_edit(initial, 1, 3, 2, [])
        rules = pb.load_rules()
        self.assertEqual([r["connected"] for r in rules], [False, True])
        # Spotify returns under a different global id. Only the Aux override
        # suppresses a default route. The separate radio feed is untouched.
        returned = [obj for obj in base() if obj.get("id") not in (1, 100)
                    and not obj["type"].endswith(":Link")]
        returned += [node(15, "spotify", "Stream/Output/Audio"), port(15, "out")]
        self.dump.return_value = returned
        restore_default_routes.synchronize(pb.Reconciler(), {1500})
        self.run.assert_called_once_with(["pw-link", "1500", "401"])
        self.engine.assert_called_with(returned, 15, 3, None, "audio")
        # A competing tool linked Aux before startup. Remove only that link.
        restored = pb.Reconciler().restore(pb.Graph(returned + [cable(15, 2), cable(15, 4)]), rules)
        by_name = {n["node"]: n["id"] for n in restored["nodes"]}
        self.assertCountEqual(restored["links"], [
            {"source": by_name["spotify"], "target": by_name[name]}
            for name in ("bus_media", "xaudioiv")])

    def test_unplug_is_not_a_saved_edit(self):
        graph = pb.Graph(base())
        rules = [graph.rule(1, 3, True)]
        pb.save_rules(rules)
        policy = pb.Reconciler()
        policy.restore(graph, rules)
        policy.restore(graph, rules)
        self.assertEqual(self.engine.call_count, 1)
        policy.restore(pb.Graph([]), rules)
        policy.restore(graph, rules)
        self.assertEqual(self.engine.call_count, 2)
        self.assertEqual(pb.load_rules(), rules)

    def test_transient_restore_retries_and_sticky_failure(self):
        graph = pb.Graph(base())
        rules = [graph.rule(1, 3, True)]
        policy = pb.Reconciler()
        self.engine.side_effect = RuntimeError("Try later")
        with patch.object(pb.time, "monotonic", return_value=0) as now:
            for t in (0, .1, .6, 3, 10):
                now.return_value = t
                self.assertIn("Try later", policy.restore(graph, rules)["warning"])
            self.assertEqual(self.engine.call_count, 3)
            self.assertIsNone(policy.retry_at)
            self.engine.side_effect = simulate
            policy.restore(pb.Graph([]), rules)
            self.assertFalse(policy.restore(graph, rules)["warning"])
            self.assertEqual(self.engine.call_count, 4)

    def test_competing_default_cannot_cause_tight_loop(self):
        graph = pb.Graph(base() + [cable(1, 2)])
        rules = [graph.rule(1, 2, False)]
        policy = pb.Reconciler()
        policy.restore(graph, rules)
        policy.restore(pb.Graph(base()), rules)
        self.assertTrue(policy.restore(graph, rules)["warning"])
        self.assertEqual(self.engine.call_count, 1)

    def test_duplicate_app_or_new_desktop_share_does_not_get_saved_links(self):
        rules = [pb.Graph(base()).rule(1, 2, True)]
        ambiguous = pb.Graph(base() + [node(5, "spotify", "Stream/Output/Audio"), port(5, "out")])
        policy = pb.Reconciler()
        status = policy.restore(ambiguous, rules)
        self.assertTrue(status["warning"])
        self.assertTrue(policy.restore(pb.Graph(base()), rules)["warning"])
        video = [node(20, "kwin_wayland", "Stream/Output/Video"), port(20, "out"),
                 node(21, "Discord", "Stream/Input/Video"), port(21, "in")]
        rules = [pb.Graph(video).rule(20, 21, True)]
        video[0] = node(20, "kwin_wayland", "Stream/Output/Video", serial=309)
        status = pb.Reconciler().restore(pb.Graph(video), rules)
        self.assertTrue(status["warning"])
        self.engine.assert_not_called()

    def test_malformed_settings_leave_live_graph_visible_and_unmodified(self):
        pb.SETTINGS.write_text("{")
        result = pb.refresh(pb.Reconciler())
        self.assertTrue(result["warning"])
        self.assertEqual(len(result["links"]), 1)
        self.engine.assert_not_called()
        self.assertEqual(pb.SETTINGS.read_text(), "{")

    def test_invalid_edits_leave_state_untouched(self):
        graph = pb.Graph(base() + [
            node(5, "Discord", "Stream/Input/Video"), port(5, "in"),
            node(6, "bus_aux_stream_in", "Stream/Input/Audio", **{"node.link-group": "send"}),
            node(7, "bus_aux_stream_out", "Stream/Output/Audio", **{"node.link-group": "send"}),
            cable(2, 6), cable(7, 3)])
        for src, dst, old in ((1, 5, None), (3, 2, None), (2, 2, None), (1, None, 2)):
            with self.assertRaises(ValueError):
                pb.apply_edit(graph, src, dst, old, [])
        with self.assertRaises(ValueError):
            pb.edit({"op": "edit", "source": "stale", "target": graph.nodes[2]["id"]})
        self.engine.assert_not_called()
        self.assertFalse(pb.SETTINGS.exists())

    def test_failed_edits_are_not_persisted(self):
        initial = pb.Graph(base())
        self.engine.side_effect = RuntimeError("Device disappeared")
        with self.assertRaises(RuntimeError):
            pb.apply_edit(initial, 1, 2, None, [])
        self.engine.side_effect = simulate
        with patch.object(pb, "save_rules", side_effect=OSError("Disk full")):
            with self.assertRaises(OSError):
                pb.apply_edit(initial, 1, 2, None, [])
        self.engine.assert_called_with(base() + [cable(1, 2)], 1, None, 2, "audio")
        self.assertFalse(pb.SETTINGS.exists())

    def test_disconnect_voice_input_is_deliberate_and_mixer_can_select_again(self):
        mic = [node(1, "alsa_input.usb", "Audio/Source"), port(1, "out", "MONO"),
               node(2, "voice_in", "Stream/Input/Audio"), port(2, "in", "MONO")]
        pb.apply_edit(pb.Graph(mic + [cable(1, 2)]), 1, None, 2, [])
        self.assertEqual(microphones.selected(), "")
        self.assertTrue(microphones.recover_saved())
        self.run.assert_not_called()
        # A running filter could retain the old target until the next reboot.
        prior = pb.Graph(mic + [cable(1, 2)])
        self.assertFalse(pb.enforce_mic_disconnect(prior).links)
        # The selector sees the previous Pulse source even without a cable.
        with patch.object(microphones, "capture", return_value={"index": 9, "source": 4}), \
             patch.object(microphones.subprocess, "check_output", return_value=json.dumps(mic)):
            microphones.switch("alsa_input.usb", 4)
        self.engine.assert_called_with(mic, 1, 2)
        self.assertEqual(microphones.selected(), "alsa_input.usb")
        self.assertEqual(pb.enforce_mic_disconnect(prior).links, {(1, 2)})


if __name__ == "__main__":
    unittest.main()
