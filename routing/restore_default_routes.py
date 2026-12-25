"""Restore the default PipeWire links when the relevant ports appear."""

import json
import queue
import re
import subprocess
import threading
import time

from microphones import recover


# Leave manual edits alone until an endpoint reappears.
DEFAULT_ROUTES = {
    "spotify": ["bus_aux", "xaudioiv"],
    "Google Chrome": ["bus_media", "xaudioiv"],
    "pengvin-audio": ["bus_game"],
    "xaudioiv": ["PengVIn"],
}
WATCHED_NODES = set(DEFAULT_ROUTES).union(*DEFAULT_ROUTES.values())
VIRTUAL_BUSES = {"bus_game", "bus_chat", "bus_media", "bus_aux"}
SURROUND_NODES = VIRTUAL_BUSES | {
    source for source, targets in DEFAULT_ROUTES.items() if VIRTUAL_BUSES.intersection(targets)
}
STEREO = ("FL", "FR")
CHANNELS = STEREO + ("FC", "LFE", "RL", "RR", "SL", "SR")
PORT_ADDED = re.compile(
    r"^\+\s*(\d+)\s+(.+):(?:output|playback|input|monitor)_(" + "|".join(CHANNELS) + r")$"
)


def restore(changed):
    objects = json.loads(subprocess.check_output(["pw-dump"]))
    nodes = {}
    ports = {}
    links = set()
    for obj in objects:
        kind = obj["type"].rsplit(":", 1)[-1]
        info = obj.get("info") or {}
        props = info.get("props", {})
        if kind == "Node":
            nodes[obj["id"]] = props.get("node.name")
        elif kind == "Port":
            ports[obj["id"]] = (props.get("node.id"), props.get("port.name"))
        elif kind == "Link":
            links.add((info["output-port-id"], info["input-port-id"]))

    for source_id, (source_node, source_port) in ports.items():
        source = nodes.get(source_node)
        if source not in DEFAULT_ROUTES:
            continue
        radio = source == "xaudioiv"
        source_prefix = "monitor_" if radio else "output_"
        if not source_port or not source_port.startswith(source_prefix):
            continue
        channel = source_port[len(source_prefix):]
        if channel not in CHANNELS:
            continue
        # Both side and rear 5.1 layouts use the matching ports of the 7.1
        # bus. Never duplicate a channel or send the extra tracks to radio.
        target_name = ("input_" if radio else "playback_") + channel
        for target_id, (target_node, target_port) in ports.items():
            target = nodes.get(target_node)
            if target not in DEFAULT_ROUTES[source] or target_port != target_name:
                continue
            if channel not in STEREO and target not in VIRTUAL_BUSES:
                continue
            if changed and source_id not in changed and target_id not in changed:
                continue
            if (source_id, target_id) not in links:
                subprocess.run(["pw-link", str(source_id), str(target_id)])


MIC_PORT = re.compile(r"^\+\s*\d+\s+(?:voice_in:input_|(?:alsa_input|bluez_input)\..+:capture_)")


def recover_microphone():
    # The Pulse bridge can publish its stream later than the native ports.
    for delay in (0, .4, 1, 2):
        time.sleep(delay)
        try:
            if recover():
                return
        except (OSError, StopIteration, subprocess.SubprocessError, ValueError):
            continue


def read_port_events(lines, events):
    for line in lines:
        if MIC_PORT.match(line):
            events.put("microphone")
            continue
        match = PORT_ADDED.match(line)
        if not match or match[2] not in WATCHED_NODES:
            continue
        if match[3] in STEREO or match[2] in SURROUND_NODES:
            events.put(int(match[1]))
    events.put(None)


def main():
    events = queue.Queue()
    with subprocess.Popen(["stdbuf", "-oL", "pw-link", "-mioI"], stdout=subprocess.PIPE, text=True) as process:
        threading.Thread(target=read_port_events, args=(process.stdout, events), daemon=True).start()
        while True:
            changed = {events.get()}
            time.sleep(0.45)
            while not events.empty():
                changed.add(events.get())
            if None in changed:
                break
            if "microphone" in changed:
                changed.remove("microphone")
                threading.Thread(target=recover_microphone, daemon=True).start()
            if changed:
                restore(changed)


if __name__ == "__main__":
    main()
