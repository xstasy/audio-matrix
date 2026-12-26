"""Restore the default PipeWire links when the relevant ports appear."""

import json
import queue
import re
import subprocess
import sys
import threading
import time

from microphones import recover
import patchbay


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


def restore(changed, objects=None, managed=()):
    if objects is None:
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
            if (source_node, target_node) in managed:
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


def read_port_events(lines, events, watch_graph=False):
    for line in lines:
        # An external link, camera, converter or non-default application may
        # have appeared or disappeared without touching any watched port.
        if watch_graph:
            events.put("graph")
        if MIC_PORT.match(line):
            events.put("microphone")
            continue
        match = PORT_ADDED.match(line)
        if not match or match[2] not in WATCHED_NODES:
            continue
        if match[3] in STEREO or match[2] in SURROUND_NODES:
            events.put(int(match[1]))
    events.put(None)


def synchronize(policy, changed, saved_only=False):
    with patchbay.lock():
        graph = patchbay.Graph(patchbay.dump())
        rules = patchbay.load_rules()
        if changed and not saved_only:
            managed = {(graph.match(r, "source"), graph.match(r, "target")) for r in rules}
            restore(changed, graph.objects, managed)
        status = policy.restore(graph, rules)
        if status["warning"]:
            print(status["warning"], file=sys.stderr)


def main():
    saved_only = "--saved-only" in sys.argv[1:]
    events = queue.Queue()
    policy = patchbay.Reconciler()
    with subprocess.Popen(["stdbuf", "-oL", "pw-link", "-mioIl"], stdout=subprocess.PIPE,
                          text=True, errors="replace") as process:
        events.put("graph")
        threading.Thread(target=read_port_events, args=(process.stdout, events, True), daemon=True).start()
        while True:
            timeout = None if policy.retry_at is None else max(0, policy.retry_at - time.monotonic())
            try:
                changed = {events.get(timeout=timeout)}
                time.sleep(0.45)
            except queue.Empty:
                changed = set()
            policy.retry_at = None
            while not events.empty():
                changed.add(events.get())
            if None in changed:
                break
            if "microphone" in changed:
                changed.remove("microphone")
                threading.Thread(target=recover_microphone, daemon=True).start()
            changed.discard("graph")
            try:
                synchronize(policy, changed, saved_only)
            except patchbay.ERRORS as error:
                print(f"Could not restore audio routes: {error}", file=sys.stderr)


if __name__ == "__main__":
    main()
