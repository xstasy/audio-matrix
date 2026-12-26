"""List physical output devices and update the two Audio Matrix output slots."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time


CONFIG = Path(os.environ.get("AUDIO_MATRIX_CONFIG") or
              Path(__file__).resolve().parent.parent / "matrix.conf")
CHANNELS = ("game", "chat", "media", "aux")
SLOT_TAGS = ("maxwell", "spdif")
TARGET = re.compile(r'("target.object": ")((?:alsa_output|bluez_output)\.[^"]+)(")')
SINK_NAME = re.compile(r"(?:alsa_output|bluez_output)\.[\w.:+-]+")


def pactl_list(kind):
    return json.loads(subprocess.check_output(["pactl", "-f", "json", "list", kind]))


def save_config(data):
    with tempfile.NamedTemporaryFile(dir=CONFIG.parent, delete=False, mode="w", encoding="utf-8") as file:
        candidate = Path(file.name)
        try:
            file.write(data)
            file.close()
            os.replace(candidate, CONFIG)
        finally:
            candidate.unlink(missing_ok=True)


def stream_by_node():
    return {stream["properties"].get("node.name"): stream for stream in pactl_list("sink-inputs")}


def restart_matrix():
    subprocess.run(["systemctl", "--user", "restart", "audio-matrix.service"], check=True)


def wait_for_outputs(destinations, sinks):
    # Pulse can acknowledge a move before WirePlumber has finished relinking.
    deadline = time.monotonic() + 2.4
    while True:
        actual = stream_by_node()
        if all(actual.get(node, {}).get("sink") == sinks[sink]["index"]
               for node, sink in destinations.items()):
            return
        if time.monotonic() >= deadline:
            raise RuntimeError("Route verification failed")
        time.sleep(.08)


def switch_output(config, targets, sinks, slot, device):
    if device not in sinks:
        raise ValueError("Device disappeared")
    if len(targets) != 2 * len(CHANNELS) or targets != targets[:2] * len(CHANNELS):
        raise ValueError("Unexpected routing configuration")

    previous = targets[:2]
    selected = previous.copy()
    if device == previous[1 - slot]:
        selected.reverse()
    else:
        selected[slot] = device
    if previous == selected:
        return

    replacements = iter(selected * len(CHANNELS))
    updated = TARGET.sub(lambda match: match[1] + next(replacements) + match[3], config)
    destinations = {
        f"bus_{channel}_{tag}_out": selected[index]
        for index, tag in enumerate(SLOT_TAGS)
        if previous[index] != selected[index]
        for channel in CHANNELS
    }
    running = stream_by_node()
    save_config(updated)
    try:
        if destinations.keys() <= running.keys():
            for node, sink in destinations.items():
                subprocess.run(["pactl", "move-sink-input", str(running[node]["index"]), sink], check=True)
        else:
            restart_matrix()

        wait_for_outputs(destinations, sinks)
    except Exception:
        save_config(config)
        restart_matrix()
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("slot", type=int, choices=(0, 1), nargs="?")
    parser.add_argument("device", nargs="?")
    args = parser.parse_args()
    if (args.slot is None) != (args.device is None):
        parser.error("slot and device must be specified together")

    config = CONFIG.read_text(encoding="utf-8")
    targets = [match[2] for match in TARGET.finditer(config)]
    sinks = {
        sink["name"]: sink
        for sink in pactl_list("sinks")
        if SINK_NAME.fullmatch(sink["name"])
    }
    if args.slot is None:
        print(json.dumps({
            "selected": targets[:2],
            "devices": {name: sink["description"] for name, sink in sinks.items()},
        }))
    else:
        switch_output(config, targets, sinks, args.slot, args.device)


if __name__ == "__main__":
    main()
