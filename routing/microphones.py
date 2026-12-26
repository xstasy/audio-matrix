"""Move just the voice capture stream and persist the verified source."""
import fcntl
import json
import os
from pathlib import Path
import time
import re
import subprocess
import sys
import patch_engine
from switch_outputs import CONFIG, pactl_list, save_config, restart_matrix


# voice_in has node.dont-fallback and node.linger. Keep a non-existent
# target when intentionally unplugged, including across filter restarts.
DISCONNECTED = "matrix_voice_disconnected"
HARDWARE = re.compile(r"(alsa_input|bluez_input)\.[\w.:+-]+")


def capture():
    return next(s for s in pactl_list("source-outputs")
                if s["properties"].get("node.name") == "voice_in")


def saved_target(config):
    return re.search(r'"node\.name"\s*:\s*"voice_in"[^}]*"target\.object"\s*:\s*"([^"]+)"', config)


def selected():
    target = saved_target(CONFIG.read_text())
    if not target:
        raise ValueError("Missing Voice Mic configuration")
    return "" if target[1] == DISCONNECTED else target[1]


def disconnect():
    """Record a verified disconnection while holding the mic switch lock."""
    config = CONFIG.read_text()
    target = saved_target(config)
    if not target:
        raise ValueError("Missing Voice Mic configuration")
    save_config(config[:target.start(1)] + DISCONNECTED + config[target.end(1):])


def wait_for_source(index):
    # Pulse acknowledges a move before WirePlumber has finished relinking.
    for _ in range(30):
        time.sleep(.08)
        try:
            if capture()["source"] == index:
                return True
        except StopIteration:
            pass
    return False


def ensure_connected(name):
    # After removing the physical cable, Pulse can keep reporting the old
    # source even when another move to that same source returned success.
    objects = json.loads(subprocess.check_output(["pw-dump"], timeout=4))
    names = {o["id"]: (o.get("info") or {}).get("props", {}).get("node.name")
             for o in objects if o["type"].endswith(":Node")}

    def unique(wanted):
        matches = [i for i, n in names.items() if n == wanted]
        if len(matches) != 1:
            raise RuntimeError("Cannot identify the microphone safely")
        return matches[0]

    src, dst = unique(name), unique("voice_in")
    sources = {s for s, t in patch_engine.connections(objects) if t == dst}
    if sources and sources != {src}:
        raise RuntimeError("Voice Mic is connected to a different source")
    if not sources:
        patch_engine.edit(objects, src, dst)


def lock_file():
    runtime = Path(os.getenv("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}")
    return (runtime / "audio-matrix-mic.lock").open("a")


def recover():
    with lock_file() as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        return recover_saved()


def recover_saved():
    """Resolve the saved name again when USB or Bluetooth changes numeric IDs."""
    config = CONFIG.read_text()
    target = saved_target(config)
    if not target:
        return False
    if target[1] == DISCONNECTED:
        return True
    source = next((s for s in pactl_list("sources") if s["name"] == target[1]), None)
    if not source:
        return False
    stream = capture()
    if stream["source"] == source["index"]:
        return True
    if stream["source"] not in (None, 4294967295) or CONFIG.read_text() != config:
        return False
    subprocess.run(["pactl", "move-source-output", str(stream["index"]), source["name"]],
                   check=True, timeout=3)
    return wait_for_source(source["index"])


def main():
    sources = {s["name"]: s for s in pactl_list("sources")
               if HARDWARE.fullmatch(s["name"])}
    if len(sys.argv) == 1:
        print(json.dumps({"selected": selected(), "devices":
              {k: v["description"] for k, v in sources.items()}}))
        return
    name = sys.argv[1]
    source = sources[name]
    with lock_file() as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        switch(name, source["index"], sys.argv[2:] == ["--reload"])


def switch(name, index, reload_filters=False, verify_graph=False):
    config = CONFIG.read_text()
    target = saved_target(config)
    if not target:
        raise ValueError("Missing Voice Mic configuration")
    verify_graph = verify_graph or target[1] == DISCONNECTED
    updated = config[:target.start(1)] + name + config[target.end(1):]
    if reload_filters:
        save_config(updated)
        try:
            restart_matrix()
            if not wait_for_source(index):
                raise RuntimeError("Voice Mic did not connect after reload")
            if verify_graph:
                ensure_connected(name)
        except Exception:
            if CONFIG.read_text() == updated:
                save_config(config)
                restart_matrix()
            raise
        return

    stream = capture()
    previous = stream["source"]
    if previous != index or verify_graph:
        try:
            subprocess.run(["pactl", "move-source-output", str(stream["index"]), name],
                           check=True, timeout=3)
            if not wait_for_source(index):
                raise RuntimeError("Voice Mic did not connect to the selected input")
            if verify_graph:
                ensure_connected(name)
            if CONFIG.read_text() != config:
                raise RuntimeError("Audio configuration changed during switch")
            save_config(updated)
        except Exception:
            if previous not in (None, 4294967295) and CONFIG.read_text() == config:
                subprocess.run(["pactl", "move-source-output", str(stream["index"]), str(previous)],
                               timeout=3)
            raise
    elif updated != config:
        save_config(updated)


if __name__ == "__main__":
    main()
