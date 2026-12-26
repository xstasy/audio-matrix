"""Test the StreamController adapter against an in-memory host without GTK or devices."""

import json
import runpy
import sys
import threading
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import MagicMock


class Action:
    def __init__(self):
        self.events = {}
        self.title = None
        self.color = None

    def add_event_assigner(self, event):
        self.events[event.default_event] = event.callback

    def get_is_present(self):
        return True

    def set_center_label(self, title):
        self.title = title

    def set_background_color(self, color):
        self.color = color


events = SimpleNamespace(DOWN="press", SHORT_TOUCH_PRESS="tap", TURN_CW="up", TURN_CCW="down")
inputs = SimpleNamespace(Key=SimpleNamespace(Events=events), Dial=SimpleNamespace(Events=events))
sys.modules["gi.repository"] = MagicMock()
sys.modules["src.backend.DeckManagement.InputIdentifier"] = SimpleNamespace(Input=inputs)
for name, value in (("ActionHolder", object), ("ActionCore", Action), ("PluginBase", object),
                    ("ActionInputSupport", object), ("EventAssigner", SimpleNamespace)):
    sys.modules["src.backend.PluginManager." + name] = SimpleNamespace(**{name: value})

folder = Path(__file__).resolve().parents[1] / "controllers/streamcontroller/io_github_xstasy_AudioMatrix"
plugin = runpy.run_path(str(folder / "main.py"))
action = plugin["MixerControl"]()
action.control_id = "bus.game.gain"
action.connection = MagicMock()
action.events["down"]()
payload = json.loads(action.connection.sendall.call_args.args[0])
assert payload == {"op": "step", "id": "bus.game.gain", "ticks": -1}
action.current = threading.Event()
action.render(action.current, {"available": True, "label": "Game", "text": "-3 dB"})
assert action.title == "Game\n-3 dB"
action.control_id = "mic.mute"
action.events["tap"]()
assert json.loads(action.connection.sendall.call_args.args[0])["op"] == "trigger"
action.render(action.current, {"available": True, "label": "Mic", "text": "On", "active": True})
assert action.color == [20, 95, 80, 255]
action.render(threading.Event(), None)
assert action.title == "Mic\nOn"
action.render(action.current, {"available": False})
assert action.title == "Missing"
action.on_remove()
assert action.current.is_set()
