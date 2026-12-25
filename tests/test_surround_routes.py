import json
import queue
import sys
import unittest
from pathlib import Path
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "routing"))
import restore_default_routes as routes


SURROUND = ("FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR")


def node(index, name):
    return {"id": index, "type": "PipeWire:Interface:Node", "info": {"props": {"node.name": name}}}


def ports(index, prefix, channels=SURROUND, offset=0):
    return [
        {"id": index * 100 + offset + i, "type": "PipeWire:Interface:Port",
         "info": {"props": {"node.id": index, "port.name": prefix + channel}}}
        for i, channel in enumerate(channels)
    ]


def link(source, target):
    return call(["pw-link", str(source), str(target)])


class SurroundRoutes(unittest.TestCase):
    def restored(self, graph, changed):
        with patch.object(routes.subprocess, "check_output", return_value=json.dumps(graph)), \
                patch.object(routes.subprocess, "run") as run:
            routes.restore(changed)
            return run.call_args_list

    def test_game_matches_names_for_each_input_layout(self):
        for channels in (SURROUND[:2], SURROUND[:6], SURROUND[:4] + ("SL", "SR"), SURROUND):
            with self.subTest(channels=channels):
                outputs = ports(1, "output_", channels)
                graph = [node(1, "pengvin-audio"), node(2, "bus_game"),
                         *outputs, *ports(2, "playback_")]
                expected = [link(100 + i, 200 + SURROUND.index(ch)) for i, ch in enumerate(channels)]
                self.assertCountEqual(self.restored(graph, {p["id"] for p in outputs}), expected)

    def test_only_new_ports_and_missing_links(self):
        graph = [node(1, "pengvin-audio"), node(2, "bus_game"),
                 *ports(1, "output_"), *ports(2, "playback_"),
                 {"id": 10, "type": "PipeWire:Interface:Link",
                  "info": {"output-port-id": 104, "input-port-id": 204}}]
        # New LFE source, existing RL link, new SR target. Leave the rest alone.
        self.assertEqual(self.restored(graph, {103, 104, 207}), [link(103, 203), link(107, 207)])

    def test_radio_stays_stereo_in_both_directions(self):
        for app, bus in (("spotify", "bus_aux"), ("Google Chrome", "bus_media")):
            with self.subTest(app=app):
                graph = [node(1, app), node(2, bus), node(3, "xaudioiv"), node(4, "PengVIn"),
                         *ports(1, "output_"), *ports(2, "playback_"), *ports(3, "playback_"),
                         *ports(3, "monitor_", offset=10), *ports(4, "input_")]
                expected = [link(100 + i, 200 + i) for i in range(8)]
                expected += [link(100, 300), link(101, 301), link(310, 400), link(311, 401)]
                self.assertCountEqual(self.restored(graph, set()), expected)

    def test_events_include_late_surround_ports_and_preserve_microphone(self):
        events = queue.Queue()
        routes.read_port_events([
            "+ 1 pengvin-audio:output_LFE", "+ 2 bus_game:playback_FC",
            "+ 3 Google Chrome:output_RR", "+ 4 bus_media:playback_SL",
            "+ 5 xaudioiv:monitor_FL", "+ 6 xaudioiv:monitor_SR",
            "+ 7 spotify:output_AUX0", "+ 8 Other:output_SR",
            "- 9 bus_game:playback_RL", "+ 10 voice_in:input_MONO",
        ], events)
        self.assertEqual(list(iter(events.get_nowait, None)), [1, 2, 3, 4, 5, "microphone"])


if __name__ == "__main__":
    unittest.main()
