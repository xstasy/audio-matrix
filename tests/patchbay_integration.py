"""Run explicitly with python3 tests/patchbay_integration.py (needs local sockets).

Use an independent PipeWire server with no hardware or session manager. Verify
stereo cable edits, saved removals, downmixing and optional synthetic video.
"""

from array import array
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time
import unittest


ROUTING = Path(__file__).resolve().parents[1] / "routing"
NATIVE_HELPER = os.getenv("AUDIO_MATRIX_NATIVE_HELPER")
if NATIVE_HELPER:
    HELPER = Path(NATIVE_HELPER).resolve(strict=True)
    WATCH = (HELPER, "nodes", "watch")
    DEFAULTS = (HELPER, "defaults")
else:
    WATCH = (sys.executable, ROUTING / "patchbay.py", "watch")
    DEFAULTS = (sys.executable, ROUTING / "restore_default_routes.py")
SERVER = """
context.properties = { core.daemon = true core.name = matrix-test support.dbus = false }
context.spa-libs = {
    audio.convert.* = audioconvert/libspa-audioconvert
    support.* = support/libspa-support
}
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-access }
    { name = libpipewire-module-adapter }
    { name = libpipewire-module-link-factory }
]
context.objects = [
    { factory = spa-node-factory args = {
        factory.name = support.node.driver node.name = Dummy-Driver
        node.group = pipewire.dummy priority.driver = 200000
    } }
"""
SINK = """
    { factory = adapter args = {
        factory.name = support.null-audio-sink node.name = %s media.class = Audio/Sink
        audio.channels = 2 audio.position = [ FL FR ]
        adapter.auto-port-config = { mode = dsp position = preserve }
    } }
"""


class PatchbayIntegration(unittest.TestCase):
    sender = "sender"

    def setUp(self):
        temp = self.enterContext(tempfile.TemporaryDirectory())
        self.options = dict(cwd=temp, env=dict(
            PATH="/usr/bin:/bin", HOME=temp, XDG_CONFIG_HOME=temp, XDG_RUNTIME_DIR=temp,
            PIPEWIRE_RUNTIME_DIR=temp, PIPEWIRE_REMOTE="matrix-test",
            PULSE_SERVER="unix:" + temp + "/no-pulse", PYTHONDONTWRITEBYTECODE="1"))
        config = Path(temp) / "matrix-test.conf"
        config.write_text(SERVER + "".join(SINK % name for name in ("bus_aux", "bus_media", "radio")) + "]")
        server = self.start("pipewire", "-c", config)
        self.wait_until(lambda: server.poll() is not None or (Path(temp) / "matrix-test").is_socket())
        self.assertIsNone(server.poll(), "Could not start the private PipeWire server")

    def start(self, *args, **kwargs):
        process = self.enterContext(subprocess.Popen(args, **self.options, **kwargs))
        self.addCleanup(self.stop, process)
        return process

    @staticmethod
    def stop(process):
        if process.poll() is None:
            if process.stdin:
                process.stdin.close()
            else:
                process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()

    def run_cli(self, *args):
        return subprocess.check_output(args, **self.options, text=True, timeout=4)

    def wait_until(self, ready):
        deadline = time.monotonic() + 4
        while not ready():
            if time.monotonic() >= deadline:
                self.fail("Timed out waiting for private PipeWire graph")
            time.sleep(.03)

    def play(self):
        props = "{ node.name = %s adapter.auto-port-config = { mode = dsp position = preserve } }"
        app = self.start("pw-cat", "-p", "--raw", "--target", "0", "--channels", "2",
                         "--channel-map", "FL,FR", "-P", props % self.sender, "/dev/zero")
        self.wait_until(lambda: self.sender + ":output_FR" in self.run_cli("pw-link", "-o"))
        return app

    def watch(self):
        self.backend = self.start(*WATCH, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, bufsize=0)

    def receive(self):
        self.assertTrue(select.select([self.backend.stdout], [], [], 5)[0], "No watch response")
        line = self.backend.stdout.readline()
        self.assertTrue(line, "Watch process exited")
        event = json.loads(line)
        self.assertFalse(event.get("error") or event.get("warning"), event)
        return event

    def check_routes(self, *targets):
        event = self.receive()
        self.assertEqual(event["op"], "graph")
        self.ids = {node["node"]: node["id"] for node in event["nodes"]}
        self.assertCountEqual([(link["source"], link["target"]) for link in event["links"]],
                              [(self.ids[self.sender], self.ids[target]) for target in targets])
        self.check_ports(*targets)

    def check_ports(self, *targets):
        # Inspect the actual port pairs independently of the backend's grouping.
        pairs = []
        for line in self.run_cli("pw-link", "-ol").splitlines():
            if not line.startswith(" "):
                source = line
            elif "|->" in line:
                pairs.append((source, line.split("|->", 1)[1].strip()))
        self.assertCountEqual(pairs, [(self.sender + ":output_" + ch, target + ":playback_" + ch)
                                      for target in targets for ch in ("FL", "FR")])

    def edit(self, target="", old=""):
        command = dict(op="edit", source=self.ids[self.sender], target=target and self.ids[target],
                       old=old and self.ids[old])
        self.backend.stdin.write((json.dumps(command) + "\n").encode())
        while self.receive()["op"] != "result":
            pass  # A monitor notification may already have queued another snapshot.

    def test_edit_and_restore(self):
        app = self.play()
        self.watch()
        self.check_routes()
        self.edit("radio")
        self.check_routes("radio")
        self.edit("bus_aux")
        self.check_routes("radio", "bus_aux")
        self.edit("bus_media", old="bus_aux")
        self.check_routes("radio", "bus_media")
        self.edit(old="bus_media")
        self.check_routes("radio")

        # Recreate the application while the panel is closed. A competing
        # default has restored a removed cable before Nodes starts again.
        self.stop(self.backend)
        self.assertEqual(self.backend.returncode, 0)
        self.stop(app)
        self.wait_until(lambda: "sender:" not in self.run_cli("pw-link", "-o"))
        self.play()
        for ch in ("FL", "FR"):
            self.run_cli("pw-link", "sender:output_" + ch, "bus_media:playback_" + ch)
        self.watch()
        self.check_routes("radio")

    def test_saved_move_overrides_defaults_with_panel_closed(self):
        # Only the simulated app's name matches Spotify's default rule.
        self.sender = "spotify"
        self.start(*DEFAULTS)
        app = self.play()
        self.wait_until(lambda: "bus_aux:playback_FR" in self.run_cli("pw-link", "-ol"))
        self.watch()
        self.check_routes("bus_aux")
        self.edit("bus_media", old="bus_aux")
        self.check_routes("bus_media")
        self.stop(self.backend)
        self.stop(app)
        self.wait_until(lambda: "spotify:" not in self.run_cli("pw-link", "-o"))
        self.play()
        self.wait_until(lambda: "bus_media:playback_FR" in self.run_cli("pw-link", "-ol"))
        self.check_ports("bus_media")

    def test_downmix_center_signal(self):
        # A stereo link made by discarding six channels would lose all dialogue.
        # Send a tone in the center channel alone and inspect both actual outputs.
        source = Path(self.options["cwd"]) / "dialogue.raw"
        stereo = source.with_name("stereo.raw")
        tone = array("h")
        for level in (12000, -12000):
            tone.extend([0, 0, level, 0, 0, 0, 0, 0] * 64)
        source.write_bytes(tone.tobytes() * 1500)
        params = "{ node.name = %s adapter.auto-port-config = { mode = dsp position = preserve } }"
        self.start("pw-cat", "-p", "--raw", "--target", "0", "--channels", "8",
                   "--channel-map", "FL,FR,FC,LFE,RL,RR,SL,SR", "-P", params % "sender", source)
        self.start("pw-cat", "-r", "--raw", "--target", "0", "--channels", "2",
                   "--channel-map", "FL,FR", "-P", params % "receiver", stereo)
        self.wait_until(lambda: "sender:output_SR" in self.run_cli("pw-link", "-o")
                        and "receiver:input_FR" in self.run_cli("pw-link", "-i"))
        self.watch()
        self.check_routes()
        self.edit("receiver")
        graph = self.receive()
        self.assertEqual(graph["links"], [{"source": self.ids["sender"], "target": self.ids["receiver"]}])
        self.assertFalse(any(n["node"].startswith("matrix_patch_") for n in graph["nodes"]))
        self.wait_until(lambda: stereo.stat().st_size >= 65536)
        samples = array("h", stereo.read_bytes()[:65536])
        self.assertGreater(max(samples[::2]), 500)
        self.assertEqual(samples[::2], samples[1::2])
        self.edit(old="receiver")
        self.assertEqual(self.receive()["links"], [])
        self.wait_until(lambda: "matrix_patch_" not in self.run_cli("pw-link", "-io"))

    def test_video(self):
        try:
            self.run_cli("gst-launch-1.0", "--version")
            for plugin in ("videotestsrc", "pipewiresink", "pipewiresrc"):
                self.run_cli("gst-inspect-1.0", plugin)
        except (FileNotFoundError, subprocess.CalledProcessError):
            self.skipTest("Optional GStreamer test source or PipeWire plugin unavailable")
        # Use generated frames and a dummy receiver. No camera or desktop capture.
        caps = "video/x-raw,width=480,height=240,format=RGB,framerate=12/1"
        self.start("gst-launch-1.0", "-q", "videotestsrc", "is-live=true", "!", caps, "!",
                   "pipewiresink", "mode=provide", "stream-properties=props,node.name=sender")
        self.start("gst-launch-1.0", "-q", "pipewiresrc", "stream-properties=props,node.name=receiver",
                   "!", caps, "!", "fakesink")
        self.wait_until(lambda: "sender:" in self.run_cli("pw-link", "-o")
                        and "receiver:" in self.run_cli("pw-link", "-i"))
        self.watch()
        self.check_routes()
        self.edit("receiver")
        graph = self.receive()
        self.assertEqual(graph["links"], [{"source": self.ids["sender"], "target": self.ids["receiver"]}])
        links = [o["info"] for o in json.loads(self.run_cli("pw-dump")) if o["type"].endswith(":Link")]
        self.assertEqual([(i["format"]["mediaType"], i["state"]) for i in links], [("video", "active")])
        self.edit(old="receiver")
        self.assertEqual(self.receive()["links"], [])


if __name__ == "__main__":
    unittest.main()
