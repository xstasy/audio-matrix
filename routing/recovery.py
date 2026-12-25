"""User-session watchdog. Only a new crash or explicit request triggers repairs."""
import configparser
import json
import os
from pathlib import Path
import queue
import re
import signal
import subprocess
import threading
import time

from switch_outputs import CHANNELS, CONFIG, SLOT_TAGS, TARGET

PORTALS = ("plasma-xdg-desktop-portal-kde.service", "xdg-desktop-portal.service")
MATRIX = ("audio-matrix.service", "audio-matrix-defaults.service")
STACK = ("pipewire.service", "pipewire-pulse.service", "wireplumber.service")
PREFS = Path(os.getenv("XDG_CONFIG_HOME") or Path.home() / ".config") / "LocalAudio/Recovery.ini"
RUNTIME = Path(os.getenv("XDG_RUNTIME_DIR", "/run/user/%d" % os.getuid())) / "audio-matrix-recovery"
COOLDOWN = 120


def enabled(key):
    config = configparser.ConfigParser(interpolation=None)
    try:
        config.read(PREFS)
        return config.getboolean("General", key, fallback=True)
    except (configparser.Error, ValueError):
        return False


def run(*args, timeout=5):
    try:
        return subprocess.check_output(args, text=True, timeout=timeout).strip()
    except (OSError, subprocess.SubprocessError) as error:
        print(error)
        return ""


def restart(*units):
    print("Restarting", *units)
    run("systemctl", "--user", "restart", *units, timeout=30)


def inspect_graph():
    # Separate unavailable hardware from failures a service restart can fix.
    issues = set()
    targets = TARGET.findall(CONFIG.read_text())[:2]
    if len(targets) != 2:
        return {"Invalid output configuration"}
    try:
        graph = json.loads(run("pw-dump"))
        sinks = json.loads(run("pactl", "-f", "json", "list", "sinks"))
        streams = json.loads(run("pactl", "-f", "json", "list", "sink-inputs"))
        sources = json.loads(run("pactl", "-f", "json", "list", "sources"))
    except ValueError:
        return {"audio server"}
    devices = {s["name"]: s["index"] for s in sinks}
    routes = {s["properties"].get("node.name"): s["sink"] for s in streams}
    for index, tag in enumerate((*SLOT_TAGS, "stream")):
        target = "bus_stream" if index == 2 else targets[index][1]
        if target not in devices:
            issues.add("A2" if index == 2 else f"A{index} offline")
        elif any(routes.get(f"bus_{channel}_{tag}_out") != devices[target] for channel in CHANNELS):
            issues.add(f"A{index} routes")
    if not any(s["name"] == "voice_out" for s in sources):
        issues.add("Voice Mic")
    for obj in graph:
        if obj["type"] != "PipeWire:Interface:Node":
            continue
        info = obj.get("info") or {}
        props = info.get("props", {})
        if info.get("state") == "error" and "discord_capture" in str(props).lower():
            issues.add("Discord capture")
    return issues


def check():
    issues = inspect_graph()
    states = run("systemctl", "--user", "show", "-p", "ActiveState", "--value",
                 *PORTALS, *MATRIX, *STACK).split()
    for i, unit in enumerate((*PORTALS, *MATRIX, *STACK)):
        if i >= len(states) or states[i] != "active":
            issues.add(unit)
    return issues


def publish(message):
    temp = RUNTIME / "status.tmp"
    temp.write_text(message)
    temp.replace(RUNTIME / "status")


def report(issues):
    return ", ".join(sorted(issues)) or "Healthy"


def recover(manual, portal_error):
    publish("Checking audio…")
    time.sleep(2)
    issues = check()
    print("Before recovery:", report(issues))
    if manual or portal_error or "Discord capture" in issues:
        restart(*PORTALS)
    elif issues.intersection(PORTALS):
        restart(*(unit for unit in PORTALS if unit in issues))
    if issues.intersection({"Voice Mic", MATRIX[0], "A0 routes", "A1 routes", "A2 routes"}):
        restart(*MATRIX)
    elif MATRIX[1] in issues:
        restart(MATRIX[1])
    time.sleep(2)
    issues = check()
    print("After soft recovery:", report(issues))
    audio = issues.difference(PORTALS, {"A0 offline", "A1 offline", "Invalid output configuration", *MATRIX})
    if audio and enabled("full") and (manual or enabled("automatic")):
        publish("Restarting audio…")
        # Both Matrix units are PartOf pipewire.service, including panel --restore.
        restart(*STACK, *MATRIX)
        restart(*PORTALS)
        time.sleep(3)
        issues = check()
    publish(report(issues))
    print("Recovery finished:", report(issues))


def event(entry):
    if (entry.get("COREDUMP_COMM") == "Discord" and
            entry.get("COREDUMP_UID") == str(os.getuid())):
        return "crash"
    if entry.get("_UID") != str(os.getuid()):
        return
    msg = entry.get("MESSAGE") or ""
    if not isinstance(msg, str):
        return
    if (entry.get("SYSLOG_IDENTIFIER", "").lower() == "discord" or
            entry.get("_COMM", "").lower() == "discord"):
        if re.search(r"""render-process-gone\s*\{\s*reason:\s*['"](crashed|oom|abnormal-exit)['"]""", msg):
            return "crash"
    if entry.get("_SYSTEMD_USER_UNIT") in PORTALS and re.search(
            "PipeWire remote error|can't import mem id|error changing node state", msg, re.I):
        return "portal"


def follow(events):
    fields = "MESSAGE,_UID,_COMM,SYSLOG_IDENTIFIER,COREDUMP_COMM,COREDUMP_UID,_SYSTEMD_USER_UNIT"
    args = ["journalctl", "-b", "-f", "-n0", "-o", "json", "--output-fields=" + fields,
            "COREDUMP_COMM=Discord", "+", "SYSLOG_IDENTIFIER=discord", "+", "_COMM=Discord",
            "+", "_COMM=discord", "+", *["_SYSTEMD_USER_UNIT=" + u for u in PORTALS]]
    with subprocess.Popen(args, stdout=subprocess.PIPE, text=True) as journal:
        for line in journal.stdout:
            kind = event(json.loads(line))
            if kind:
                events.put(kind)


def main():
    events = queue.SimpleQueue()
    signal.signal(signal.SIGUSR1, lambda *_: events.put("manual"))
    reader = threading.Thread(target=follow, args=(events,), daemon=True)
    reader.start()
    stamp = RUNTIME / "last"
    portal = -120
    print("Watching for Discord crashes")
    publish(report(check()))
    while reader.is_alive():
        try:
            kind = events.get(timeout=20)
        except queue.Empty:
            publish(report(check()))
            continue
        now = time.monotonic()
        if kind == "portal":
            portal = now
            continue
        manual = kind == "manual"
        if not manual and not enabled("automatic"):
            continue
        last = float(stamp.read_text() or 0) if stamp.exists() else -COOLDOWN
        if 0 <= now - last < COOLDOWN:
            print(kind, "skipped during cooldown")
            publish("Recovery cooldown · " + report(check()))
            continue
        stamp.write_text(str(now))
        print("Recovery requested:", kind)
        recover(manual, now - portal < 120)
        portal = -120
    raise RuntimeError("Journal monitor stopped")


if __name__ == "__main__":
    main()
