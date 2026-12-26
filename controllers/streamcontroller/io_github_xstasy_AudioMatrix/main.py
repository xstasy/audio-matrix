"""StreamController action for Linux keys and Stream Deck + dials."""

import json
import os
import socket
import threading

from gi.repository import Adw, GLib, Gtk
from src.backend.DeckManagement.InputIdentifier import Input
from src.backend.PluginManager.ActionCore import ActionCore
from src.backend.PluginManager.ActionHolder import ActionHolder
from src.backend.PluginManager.ActionInputSupport import ActionInputSupport
from src.backend.PluginManager.EventAssigner import EventAssigner
from src.backend.PluginManager.PluginBase import PluginBase


class AudioMatrix(PluginBase):
    def __init__(self):
        super().__init__()
        self.add_action_holder(ActionHolder(
            plugin_base=self, action_core=MixerControl, action_name="Mixer control",
            action_id_suffix="control", icon=Gtk.Image(icon_name="audio-volume-high-symbolic"),
            action_support={Input.Key: ActionInputSupport.SUPPORTED,
                            Input.Dial: ActionInputSupport.SUPPORTED,
                            Input.Touchscreen: ActionInputSupport.UNSUPPORTED}))
        self.register()


class MixerControl(ActionCore):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.current = None
        self.connection = None
        self.control_id = ""
        for name, event, ticks in [
            ("Press", Input.Key.Events.DOWN, 0),
            ("Dial press", Input.Dial.Events.DOWN, 0),
            ("Touch", Input.Dial.Events.SHORT_TOUCH_PRESS, 0),
            ("Raise", Input.Dial.Events.TURN_CW, 1),
            ("Lower", Input.Dial.Events.TURN_CCW, -1),
        ]:
            self.add_event_assigner(EventAssigner(
                id=name.lower().replace(" ", "-"), ui_label=name, default_event=event,
                callback=lambda data=None, n=ticks: self.send(n)))

    def get_config_rows(self):
        row = Adw.EntryRow(title="Audio Matrix action ID")
        row.set_text(self.get_settings().get("id", ""))
        row.set_show_apply_button(True)

        def apply(entry):
            self.set_settings({"id": entry.get_text().strip()})
            self.on_ready()

        row.connect("apply", apply)
        return [row]

    def send(self, ticks):
        conn = self.connection
        if conn is None:
            return
        msg = {"op": "step" if ticks else "trigger", "id": self.control_id, "ticks": ticks}
        try:
            conn.sendall((json.dumps(msg) + "\n").encode())
        except OSError:
            # Reconnect for feedback only. Never replay a stale key press.
            pass

    def on_ready(self):
        self.stop()
        self.control_id = self.get_settings().get("id", "").strip()
        self.current = threading.Event()
        if not self.control_id:
            self.set_center_label("Set ID")
            return
        threading.Thread(target=self.watch, args=(self.control_id, self.current), daemon=True).start()

    def watch(self, control_id, stop):
        path = os.path.join(os.environ.get("XDG_RUNTIME_DIR", ""), "audio-matrix-controls")
        while not stop.is_set():
            try:
                with socket.socket(socket.AF_UNIX) as conn:
                    conn.connect(path)
                    if stop.is_set():
                        return
                    self.connection = conn
                    conn.sendall((json.dumps({"op": "watch", "id": control_id}) + "\n").encode())
                    with conn.makefile("rb") as stream:
                        for line in stream:
                            if stop.is_set():
                                return
                            state = json.loads(line)
                            if state.get("id") == control_id:
                                GLib.idle_add(self.render, stop, state)
            except (OSError, ValueError):
                pass
            if stop.is_set():
                return
            self.connection = None
            GLib.idle_add(self.render, stop, None)
            stop.wait(1.5)

    def render(self, stop, state):
        if self.current is not stop or not self.get_is_present():
            return False
        title = "Offline" if state is None else state["label"] if state["available"] else "Missing"
        value = (state or {}).get("text", "")
        self.set_background_color([20, 95, 80, 255] if (state or {}).get("active") else [20, 33, 49, 255])
        self.set_center_label(title[:12] + ("\n" + value if value else ""))
        return False

    def stop(self):
        if self.current:
            self.current.set()
        conn, self.connection = self.connection, None
        if conn is not None:
            try:
                conn.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def on_removed_from_cache(self):
        self.stop()

    def on_remove(self):
        self.stop()
