"""Audio Matrix graph and routing policy. Only explicit edits change saved intent."""

from collections import defaultdict
from contextlib import contextmanager
import fcntl
import json
import os
from pathlib import Path
import queue
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time
import uuid

import microphones
import patch_engine


SETTINGS = Path(os.getenv("XDG_CONFIG_HOME") or Path.home() / ".config") / "LocalAudio/Nodes.json"
SEND = re.compile(r"bus_(game|chat|media|aux)_(maxwell|spdif|stream)_(in|out)")
# A sanitized dump may lack the server cookie. Never infer a session match
# across processes on the basis of an object id alone in that case.
SESSION = uuid.uuid4().hex


def dump():
    return json.loads(subprocess.check_output(["pw-dump"], timeout=4))


def display_name(props, kind):
    name = props["node.name"]
    if name == "voice_in":
        return "Mic processing"
    if name == "kwin_wayland":
        return "KWin"
    if name == "discord_capture":
        return "Discord capture"
    if name == "WEBRTC VoiceEngine" and props.get("application.process.binary") == "Discord":
        return "Discord mic" if kind == "consumer" else "Discord Voice"
    if kind in ("app", "consumer") and props.get("application.name"):
        return props["application.name"]
    nick = props.get("node.nick")
    if nick and not nick.startswith("USB Audio"):
        return nick
    return props.get("node.description") or name


def describe(node_id, props, ports, serial, cookie):
    name = props.get("node.name", "")
    if (not name or name.startswith(("matrix_meter_", "matrix_spatial_preview"))
            or SEND.fullmatch(name) or patch_engine.is_helper(props)):
        return
    cls = props.get("media.class", "")
    if "Video" in cls:
        media = "video"
    elif "Audio" in cls or any(p.get("audio.channel") for p in ports):
        media = "audio"
    else:
        return
    directions = {p.get("port.direction") for p in ports if not p.get("port.control")}
    kind = "filter"
    if cls.startswith("Stream/Output/"):
        kind = "app"
    elif cls.startswith("Stream/Input/"):
        kind = "consumer"
    elif "/Sink" in cls:
        kind = "sink"
    elif "/Source" in cls:
        kind = "source"
    if name == "voice_in":
        kind = "filter"
        directions.discard("out")  # its monitor bypasses Voice Mic processing
    app = (props.get("application.id") or props.get("application.process.binary")
           or props.get("application.name", ""))
    # Keep independent roles of a single app separate. Never persist PIDs,
    # numeric device indexes, media titles or the channel count as identity.
    key = json.dumps([media, kind, name, app, props.get("media.role", ""), serial],
                     separators=(",", ":"))
    return dict(id=f"{cookie}:{props.get('object.serial', node_id)}",
                key=key, name=display_name(props, kind), node=name,
                icon=props.get("application.icon-name", ""), kind=kind, media=media,
                input="in" in directions, output="out" in directions)


class Graph:
    """Keep PipeWire global ids inside this snapshot. Expose serials to the UI."""

    def __init__(self, objects):
        self.objects = objects
        self.nodes = {}
        self.ports = defaultdict(list)
        self.by_key = defaultdict(list)
        self.session_only = set()
        self.internal = set()
        devices, raw, filters = {}, {}, defaultdict(dict)
        cookie = SESSION
        for obj in objects:
            info = obj.get("info") or {}
            p = info.get("props", {})
            kind = obj["type"].rsplit(":", 1)[-1]
            if kind == "Core":
                cookie = info.get("cookie", SESSION)
            elif kind == "Device":
                devices[obj["id"]] = p.get("device.serial", "")
            elif kind == "Port" and "node.id" in p:
                self.ports[int(p["node.id"])].append(p)
            elif kind == "Node":
                i = obj["id"]
                raw[i] = p
                if p.get("node.link-group"):
                    filters[p["node.link-group"]][p.get("media.class")] = i
        for i, p in raw.items():
            serial = p.get("device.serial") or devices.get(p.get("device.id"), "")
            node = describe(i, p, self.ports[i], serial, cookie)
            if not node:
                continue
            self.nodes[i] = node
            self.by_key[node["key"]].append(i)
            # A KWin node can represent a different window in a new share.
            # Reusing its name, device path or numeric id is unsafe.
            if node["media"] == "video" and (p.get("media.role") == "Screen"
                                              or (node["output"] and not serial)):
                self.session_only.add(i)
        for group in filters.values():
            start = group.get("Stream/Input/Audio")
            end = group.get("Stream/Output/Audio", group.get("Audio/Source"))
            if start is not None and end is not None:
                self.internal.add((start, end))
        self.links = patch_engine.connections(objects)

    def snapshot(self, warning=""):
        links = [dict(source=self.nodes[s]["id"], target=self.nodes[t]["id"])
                 for s, t in sorted(self.links) if s in self.nodes and t in self.nodes]
        return dict(op="graph", nodes=list(self.nodes.values()), links=links, warning=warning)

    def resolve(self, token):
        if not token:
            return None
        for i, node in self.nodes.items():
            if node["id"] == token:
                return i
        raise ValueError("The endpoint went away. Please try again.")

    def validate(self, source, target, old=None):
        if source is None or (target is None and old is None):
            raise ValueError("Choose a source and destination.")
        if old is not None and (source, old) not in self.links:
            raise ValueError("The connection has already changed.")
        if target is None:
            return
        src, dst = self.nodes[source], self.nodes[target]
        if not src["output"] or not dst["input"] or src["media"] != dst["media"]:
            raise ValueError("Choose a matching output and input.")
        if dst["node"] == "voice_in" and not microphones.HARDWARE.fullmatch(src["node"]):
            raise ValueError("Choose a physical microphone for Voice Mic.")
        # Follow both visible links and hidden filter paths, including sends
        # muted today which could become audible when the Mixer unmutes them.
        adjacent = defaultdict(set)
        for a, b in self.links | self.internal:
            if (a, b) != (source, old):
                adjacent[a].add(b)
        todo, visited = [target], set()
        while todo:
            i = todo.pop()
            if i == source:
                raise ValueError("This cable would create a feedback loop.")
            if i not in visited:
                visited.add(i)
                todo.extend(adjacent[i])

    def rule(self, source, target, connected):
        rule = {"connected": connected}
        for field, i in (("source", source), ("target", target)):
            node = self.nodes[i]
            rule[field] = node["key"]
            if i in self.session_only or len(self.by_key[node["key"]]) > 1:
                rule[field + "Id"] = node["id"]
        return rule

    def match(self, rule, field):
        matches = self.by_key.get(rule[field], [])
        token = rule.get(field + "Id")
        if token:
            return next((i for i in matches if self.nodes[i]["id"] == token), None)
        return matches[0] if len(matches) == 1 else None

    def update_rules(self, rules, source, target, connected):
        """A new edit replaces older intent for just this pair, including stale share pins."""
        rule = self.rule(source, target, connected)

        def same_pair(previous):
            return all(previous[k] == rule[k] and self.match(previous, k) in (None, i)
                       for k, i in (("source", source), ("target", target)))

        return [r for r in rules if not same_pair(r)] + [rule]

    def identity(self, source, target):
        # Port replacement matters too, e.g. a stereo app switching to 5.1.
        return tuple((self.nodes[i]["id"], tuple(sorted(
            (p.get("object.serial", p.get("port.id", 0)), p.get("audio.channel", ""))
            for p in self.ports[i])))
            for i in (source, target))


def load_rules():
    try:
        data = json.loads(SETTINGS.read_text())
    except FileNotFoundError:
        return []
    if not isinstance(data, list) or not all(
        isinstance(r, dict) and type(r.get("connected")) is bool
        and all(isinstance(r.get(k), str) for k in ("source", "target")) for r in data
    ):
        raise ValueError("Invalid Nodes routing settings.")
    return data


@contextmanager
def lock():
    # The defaults service and panel can both see an endpoint appear.
    # Serialize the fresh dump, edit and atomic save across both processes.
    SETTINGS.parent.mkdir(parents=True, exist_ok=True)
    with SETTINGS.with_suffix(".lock").open("a") as handle:
        fcntl.flock(handle, fcntl.LOCK_EX)
        yield


def save_rules(rules):
    with tempfile.NamedTemporaryFile(dir=SETTINGS.parent, mode="w", delete=False) as f:
        path = Path(f.name)
        try:
            json.dump(rules, f, indent=2)
            f.flush()
            os.fsync(f.fileno())
            os.replace(path, SETTINGS)
        finally:
            path.unlink(missing_ok=True)


def switch_mic(name):
    if name:
        source = next((s for s in microphones.pactl_list("sources") if s["name"] == name), None)
        if not source:
            raise RuntimeError("The microphone is offline.")
        microphones.switch(name, source["index"], verify_graph=True)
    else:
        microphones.disconnect()


def apply_edit(graph, source, target, old, rules):
    graph.validate(source, target, old)
    if target is not None and (source, target) in graph.links:
        raise ValueError("That cable already exists.")
    new_mic = graph.nodes.get(target, {}).get("node") == "voice_in"
    old_mic = graph.nodes.get(old, {}).get("node") == "voice_in"
    media = graph.nodes[source]["media"]
    # The one Voice Mic input belongs to the existing device selector. It
    # must never acquire a second, conflicting source in the general rules.
    if old is not None and not old_mic:
        rules = graph.update_rules(rules, source, old, False)
    if target is not None and not new_mic:
        rules = graph.update_rules(rules, source, target, True)
    if new_mic or old_mic:
        with microphones.lock_file() as handle:
            fcntl.flock(handle, fcntl.LOCK_EX)
            saved = microphones.selected()
            updated = None
            try:
                if new_mic:
                    switch_mic(graph.nodes[source]["node"])
                if old is not None:
                    updated = patch_engine.edit(graph.objects, source, None if new_mic else target, old, media)
                if old_mic:
                    switch_mic("")
                if target is not None and old is not None:
                    save_rules(rules)
            except Exception:
                if updated is not None:
                    if new_mic:
                        patch_engine.edit(updated, source, old)
                    elif target is not None:
                        patch_engine.edit(updated, source, None, target)
                switch_mic(saved)
                raise
    else:
        updated = patch_engine.edit(graph.objects, source, target, old, media)
        try:
            save_rules(rules)
        except OSError:
            patch_engine.edit(updated, source, old, target, media)
            raise


def edit(command):
    if command.get("op") != "edit":
        raise ValueError("Unknown graph command.")
    with lock():
        graph = Graph(dump())
        apply_edit(graph, *(graph.resolve(command.get(k)) for k in ("source", "target", "old")),
                   load_rules())


ERRORS = (OSError, subprocess.SubprocessError, RuntimeError, ValueError, KeyError, TypeError, StopIteration)


def enforce_mic_disconnect(graph):
    # A running voice_in can still remember its *old* target until the
    # filters restart. Do not let a USB reconnect undo an intentional removal.
    for src, dst in graph.links:
        if (graph.nodes.get(dst, {}).get("node") != "voice_in"
                or not microphones.HARDWARE.fullmatch(graph.nodes.get(src, {}).get("node", ""))):
            continue
        if not microphones.CONFIG.exists() or microphones.selected():
            break
        with microphones.lock_file() as handle:
            fcntl.flock(handle, fcntl.LOCK_EX)
            if not microphones.selected():
                graph = Graph(patch_engine.edit(graph.objects, src, None, dst))
    return graph


class Reconciler:
    """Restore edits on endpoint arrival, leaving unrelated apps and links alone."""

    def __init__(self):
        self.seen = set()
        self.last_remove = {}
        self.failures = {}
        self.retry_at = None
        self.ambiguous = set()

    def restore(self, graph, rules):
        if patch_engine.cleanup(graph.objects):
            graph = Graph(dump())
            self.seen.clear()
        graph = enforce_mic_disconnect(graph)
        # A second copy outliving the first does not make it a safe match
        # for the first copy's routes, especially for recording clients.
        self.ambiguous.intersection_update(n["id"] for n in graph.nodes.values())
        for ids in graph.by_key.values():
            if len(ids) > 1:
                self.ambiguous.update(graph.nodes[i]["id"] for i in ids)
        now = time.monotonic()
        seen, failures = set(), {}
        retries = []
        warning = ""
        self.last_remove = {key: stamp for key, stamp in self.last_remove.items()
                            if now - stamp < 2}
        for rule in sorted(rules, key=lambda r: r["connected"]):
            source = graph.match(rule, "source")
            target = graph.match(rule, "target")
            if (source is None or target is None
                    or ("sourceId" not in rule and graph.nodes[source]["id"] in self.ambiguous)
                    or ("targetId" not in rule and graph.nodes[target]["id"] in self.ambiguous)):
                if all(graph.by_key.get(rule[k]) for k in ("source", "target")):
                    warning = "A saved route needs relinking. Its stream cannot be identified safely."
                continue
            if graph.nodes[target]["node"] == "voice_in":
                continue
            media = graph.nodes[source]["media"]
            pair = (source, target)
            identity = graph.identity(*pair)
            connect = rule["connected"]
            if connect:
                if not graph.nodes[source]["output"] or not graph.nodes[target]["input"]:
                    continue
                if identity in self.seen or patch_engine.complete(graph.objects, *pair, media):
                    seen.add(identity)
                    continue
            elif pair not in graph.links:
                continue
            elif identity in self.last_remove:
                # Avoid a loop with external patchbays pinning the opposite policy.
                warning = "Another routing tool reconnected a removed cable."
                continue

            key = (identity, connect)
            attempt, due, message = self.failures.get(key, (0, 0, ""))
            if due is None or due > now:
                failures[key] = (attempt, due, message)
                warning = message
                if due is not None:
                    retries.append(due)
                continue
            try:
                if connect:
                    graph.validate(*pair)
                    objects = patch_engine.edit(graph.objects, source, target, None, media)
                    seen.add(identity)
                else:
                    objects = patch_engine.edit(graph.objects, source, None, target, media)
                    self.last_remove[identity] = now
                graph = Graph(objects)
            except ERRORS as error:
                warning = f"Could not restore a saved route: {error}"
                due = time.monotonic() + (.5, 1.5)[attempt] if attempt < 2 else None
                failures[key] = (attempt + 1, due, warning)
                if due is not None:
                    retries.append(due)
        self.seen, self.failures = seen, failures
        self.retry_at = min(retries, default=None)
        return graph.snapshot(warning)


def refresh(policy):
    if not SETTINGS.exists() and not (microphones.CONFIG.exists()
                                      and microphones.DISCONNECTED in microphones.CONFIG.read_text()):
        return Graph(dump()).snapshot()
    with lock():
        graph = Graph(dump())
        try:
            rules = load_rules()
            return policy.restore(graph, rules)
        except ERRORS as error:
            policy.retry_at = None
            return graph.snapshot(f"Could not restore saved connections: {error}")


def emit(value):
    print(json.dumps(value, separators=(",", ":")), flush=True)


def watch():
    # stdin and the monitor are blocking pipes. Use one worker per pipe, but
    # keep every graph read, edit and notification ordered on the main thread.
    events = queue.SimpleQueue()
    policy = Reconciler()
    signal.signal(signal.SIGTERM, lambda *_: events.put("quit"))

    def read(stream, command):
        for line in stream:
            events.put(line if command else "change")
        events.put("quit" if command else "offline")

    threading.Thread(target=read, args=(sys.stdin, True), daemon=True).start()
    while True:
        monitor = subprocess.Popen(["stdbuf", "-oL", "pw-link", "-mioIl"],
                                   stdout=subprocess.PIPE, text=True, errors="replace")
        threading.Thread(target=read, args=(monitor.stdout, False), daemon=True).start()
        deadline = 0
        try:
            while True:
                if time.monotonic() >= deadline:
                    deadline = time.monotonic() + 10
                    try:
                        emit(refresh(policy))
                        if policy.retry_at is not None:
                            deadline = min(deadline, policy.retry_at)
                    except ERRORS as error:
                        emit(dict(op="graph", nodes=[], links=[], warning=f"Graph unavailable: {error}"))
                try:
                    line = events.get(timeout=max(0, deadline - time.monotonic()))
                except queue.Empty:
                    continue
                if line == "quit":
                    return
                if line == "offline":
                    break
                if line == "change":
                    deadline = min(deadline, time.monotonic() + .16)
                    continue
                try:
                    command = json.loads(line)
                    if not isinstance(command, dict):
                        raise ValueError("Invalid command.")
                    edit(command)
                    emit(dict(op="result", error=""))
                except ERRORS as error:
                    emit(dict(op="result", error=str(error) or "The endpoint disappeared."))
                deadline = 0
        finally:
            if monitor.poll() is None:
                monitor.terminate()
            try:
                monitor.wait(timeout=1)
            except subprocess.TimeoutExpired:
                monitor.kill()
                monitor.wait()
            monitor.stdout.close()
        time.sleep(1)


if __name__ == "__main__":
    if sys.argv[1:] == ["watch"]:
        watch()
    elif sys.argv[1:] in (["snapshot"], ["snapshot", "-"]):
        emit(Graph(json.load(sys.stdin) if sys.argv[-1] == "-" else dump()).snapshot())
    else:
        sys.exit("usage: patchbay.py watch | snapshot [-]")
