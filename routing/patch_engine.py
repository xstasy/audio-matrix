"""Map logical Nodes cables to PipeWire port links.

All state is derived from pw-dump, including the two halves of any downmix.
The caller serializes edits and cleanup across the panel and restore service.
"""

import json
import logging
import re
import subprocess
import threading
import time
from collections import defaultdict


_HELPER = re.compile(r"matrix_patch_(\d+)_(\d+)_(in|out)")
_SPEAKERS = ("FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR")


def is_helper(props):
    return bool(_HELPER.fullmatch(props.get("node.name", "")))


def _control(props):
    dsp = props.get("format.dsp", "").lower()
    return props.get("port.control") or "midi" in dsp or "control" in dsp


class _Graph:
    def __init__(self, objects):
        self.objects = objects
        self.nodes = {}
        self.ports = {}
        self.links = {}
        self.between = defaultdict(set)
        self.helpers = defaultdict(dict)
        self.converters = {}
        serials = {}
        for obj in objects:
            info = obj.get("info") or {}
            props = info.get("props", {})
            kind = obj["type"].rsplit(":", 1)[-1]
            if kind == "Node":
                self.nodes[obj["id"]] = props
                serials[str(props.get("object.serial"))] = obj["id"]
                match = _HELPER.fullmatch(props.get("node.name", ""))
                if match and props.get("matrix.patch.converter") and props.get("node.virtual"):
                    self.helpers[match[1], match[2]][match[3]] = obj["id"]
            elif kind == "Port" and "node.id" in props:
                self.ports[obj["id"]] = props
            elif kind == "Link" and "output-port-id" in info and "input-port-id" in info:
                self.links[info["output-port-id"], info["input-port-id"]] = info
        for pair, info in self.links.items():
            if any(_control(self.ports.get(pid, {})) for pid in pair):
                continue
            src = info.get("output-node-id", self.ports.get(pair[0], {}).get("node.id"))
            dst = info.get("input-node-id", self.ports.get(pair[1], {}).get("node.id"))
            if src is not None and dst is not None:
                self.between[src, dst].add(pair)
        for (s, t), nodes in self.helpers.items():
            if s in serials and t in serials and len(nodes) == 2:
                self.converters[serials[s], serials[t]] = nodes["in"], nodes["out"]

    def cable(self, src, dst):
        links = self.between[src, dst].copy()
        if (src, dst) in self.converters:
            capture, playback = self.converters[src, dst]
            links.update(self.between[src, capture])
            links.update(self.between[playback, dst])
        return links


def connections(objects):
    """Return logical node pairs, including partially wired channels."""
    graph = _Graph(objects)
    hidden = {node for pair in graph.helpers.values() for node in pair.values()}
    direct = {(s, t) for s, t in graph.between if s not in hidden and t not in hidden}
    for (src, dst), (capture, playback) in graph.converters.items():
        if graph.between[src, capture] and graph.between[playback, dst]:
            direct.add((src, dst))
    return direct


def _ports(graph, node, direction, media):
    """Prefer SPA speaker roles. Port order is only a fallback for unlabeled sets."""
    props = graph.nodes.get(node, {})
    kind = props.get("media.class", "").lower().split("/")
    if ("audio" in kind or "video" in kind) and media not in kind:
        raise RuntimeError("Incompatible media types")
    selected = []
    for pid, port in graph.ports.items():
        if port["node.id"] != node or _control(port):
            continue
        name = port.get("port.name", "")
        side = port.get("port.direction")
        if not side:
            side = "out" if name.startswith(("output_", "monitor_", "capture_")) else "in"
        if side != direction:
            continue
        dsp = port.get("format.dsp", "").lower()
        if "video" in dsp and media != "video":
            continue
        if ("audio" in dsp or "audio.channel" in port) and media != "audio":
            continue
        role = port.get("audio.channel")
        if role not in _SPEAKERS:
            role = name.rsplit("_", 1)[-1]
        selected.append((int(port.get("port.id", pid)), pid, role))
    if not selected:
        raise RuntimeError(f"No compatible {media} ports available")
    selected.sort()
    if media == "video":
        if len(selected) != 1:
            raise RuntimeError("Ambiguous video ports")
        return {"video": selected[0][1]}
    roles = [role for _, _, role in selected]
    if len(roles) == 1:
        roles = ["MONO"]
    elif not any(role in _SPEAKERS for role in roles) and len(roles) in (2, 6, 8):
        positions = re.findall(r"[A-Z0-9]+", str(props.get("audio.position", "")))
        roles = (positions if len(positions) == len(roles) and set(positions).issubset(_SPEAKERS)
                 else _SPEAKERS[:len(roles)])
    if len(set(roles)) != len(roles) or not set(roles).issubset((*_SPEAKERS, "MONO")):
        raise RuntimeError("Unrecognized or ambiguous speaker layout")
    return {role: port[1] for role, port in zip(roles, selected)}


def _direct(outputs, inputs):
    if "MONO" in outputs and "MONO" not in inputs:
        if "FC" in inputs:
            return {(outputs["MONO"], inputs["FC"])}
        if "FL" in inputs and "FR" in inputs:
            return {(outputs["MONO"], inputs[k]) for k in ("FL", "FR")}
        raise RuntimeError("No front speakers for mono")
    if len(outputs) > len(inputs):
        return None  # A narrower destination requires a real mix, not a subset of ports.
    result = set()
    alternate = {"SL": "RL", "SR": "RR", "RL": "SL", "RR": "SR"}
    for role, source in outputs.items():
        name = role if role in inputs else alternate.get(role)
        if name not in inputs or (name != role and name in outputs):
            raise RuntimeError(f"No destination for {role}")
        result.add((source, inputs[name]))
    return result


def _desired(graph, source, target, media):
    outputs = _ports(graph, source, "out", media)
    inputs = _ports(graph, target, "in", media)
    direct = _direct(outputs, inputs)
    if direct is not None:
        return direct
    if (source, target) not in graph.converters:
        return None
    capture, playback = graph.converters[source, target]
    left = _ports(graph, capture, "in", media)
    right = _ports(graph, playback, "out", media)
    if outputs.keys() != left.keys() or inputs.keys() != right.keys():
        raise RuntimeError("Downmix ports do not match the requested layout")
    return {(pid, left[role]) for role, pid in outputs.items()} | {
        (right[role], pid) for role, pid in inputs.items()}


def _healthy(graph, pairs):
    return all(p in graph.links and graph.links[p].get("state") in (None, "paused", "active")
               for p in pairs)


def complete(objects, source, target, media="audio"):
    graph = _Graph(objects)
    try:
        pairs = _desired(graph, source, target, media)
    except RuntimeError:
        return False
    return bool(pairs and _healthy(graph, pairs) and pairs == graph.cable(source, target))


def _run(*args):
    try:
        return subprocess.run(args, check=True, capture_output=True, timeout=3).stdout
    except subprocess.CalledProcessError as exc:
        raise RuntimeError(exc.stderr.decode(errors="replace").strip() or f"{args[0]} failed") from exc
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise RuntimeError(str(exc)) from exc


def _dump():
    try:
        return _Graph(json.loads(_run("pw-dump")))
    except ValueError as exc:
        raise RuntimeError("Could not read PipeWire graph") from exc


def _start_converter(graph, src, dst):
    # pw-loopback normally copies by index, silently dropping extra channels.
    # Explicit DSP capture ports force the adapter to mix into the shared layout.
    outputs = _ports(graph, src, "out", "audio")
    inputs = _ports(graph, dst, "in", "audio")
    if any("object.serial" not in graph.nodes[i] for i in (src, dst)):
        raise RuntimeError("Cannot identify endpoints for the downmix")
    prefix = f"matrix_patch_{graph.nodes[src]['object.serial']}_{graph.nodes[dst]['object.serial']}"
    common = {"node.autoconnect": False, "node.virtual": True, "node.dont-reconnect": True,
              "matrix.patch.converter": True}
    capture = {**common, "node.name": prefix + "_in", "channelmix.normalize": True,
               "channelmix.mix-lfe": True,
               "node.param.PortConfig": {"direction": "Input", "mode": "dsp",
                                         "format": {"mediaType": "audio", "mediaSubtype": "raw",
                                                    "format": "F32", "channels": len(outputs),
                                                    "position": list(outputs)}}}
    playback = {**common, "node.name": prefix + "_out", "audio.channels": len(inputs),
                "audio.position": list(inputs),
                "adapter.auto-port-config": {"mode": "dsp", "position": "preserve"}}
    try:
        proc = subprocess.Popen(["pw-loopback", "-n", prefix, "-c", str(len(inputs)),
                                 "-m", json.dumps(list(inputs)), "-i", json.dumps(capture),
                                 "-o", json.dumps(playback)], stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                start_new_session=True)
    except OSError as exc:
        raise RuntimeError(f"Cannot start audio downmix: {exc}") from exc
    try:
        for _ in range(30):
            if proc.poll() is not None:
                break
            live = _dump()
            if (src, dst) in live.converters:
                try:
                    _desired(live, src, dst, "audio")
                except RuntimeError:
                    pass  # PipeWire may not have published all ports yet.
                else:
                    threading.Thread(target=proc.wait, daemon=True).start()
                    return live
            time.sleep(.025)
        raise RuntimeError("Could not configure audio downmix")
    except Exception:
        proc.terminate()
        try:
            proc.wait(timeout=1)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        raise


def _destroy(graph, node):
    # Destroying one of pw-loopback's streams shuts down both. Never signal a
    # client PID and never destroy by a stale registry ID alone.
    props = graph.nodes[node]
    if not (is_helper(props) and props.get("matrix.patch.converter") and props.get("node.virtual")):
        return False
    try:
        current = _dump().nodes.get(node, {})
        if ("object.serial" in props and current.get("object.serial") == props["object.serial"]
                and current.get("node.name") == props["node.name"]):
            _run("pw-cli", "destroy", str(node))
            return True
    except RuntimeError as error:
        # Links are already verified. Keep the saved edit and let cleanup retry.
        logging.warning("Could not remove detached downmix: %s", error)
    return False


def _layout_changed(graph, src, dst, capture, playback):
    # Some clients replace their ports in place when a movie starts. Wait for
    # both layouts to finish appearing before retiring the previous downmix.
    try:
        outputs = _ports(graph, src, "out", "audio")
        inputs = _ports(graph, dst, "in", "audio")
        if any(len(ports) < int(graph.nodes[i].get("audio.channels", 0))
               for i, ports in ((src, outputs), (dst, inputs))):
            return False
        return (outputs.keys() != _ports(graph, capture, "in", "audio").keys()
                or inputs.keys() != _ports(graph, playback, "out", "audio").keys())
    except (RuntimeError, ValueError, TypeError):
        return False


def cleanup(objects):
    """Remove only owned, detached or obsolete converters. Report a changed graph."""
    graph = _Graph(objects)
    connected = {n for edge in graph.between for n in edge}
    active = set()
    for (src, dst), (capture, playback) in graph.converters.items():
        if not _layout_changed(graph, src, dst, capture, playback):
            active.update((capture, playback))
    changed = False
    for halves in graph.helpers.values():
        nodes = set(halves.values())
        if not nodes <= active or not nodes.intersection(connected):
            changed |= _destroy(graph, next(iter(nodes)))
    return changed


def _link(pair, connect):
    command = ["pw-link"] if connect else ["pw-link", "-d"]
    _run(*command, str(pair[0]), str(pair[1]))


def _same_ports(before, now, pairs):
    for pair in pairs:
        for pid in pair:
            original = before.ports.get(pid)
            current = now.ports.get(pid)
            if not original or not current:
                return False
            for key in ("object.serial", "node.id", "port.name"):
                if original.get(key) != current.get(key):
                    return False
    return True


def _verify(before, present, absent):
    for _ in range(8):
        now = _dump()
        if not _same_ports(before, now, present | absent):
            raise RuntimeError("Ports changed during the edit")
        if _healthy(now, present) and not absent.intersection(now.links):
            return now
        time.sleep(.03)
    raise RuntimeError("PipeWire could not confirm all channels")


def _restore(before, added, removed):
    # A command may have taken effect even if pw-link timed out.
    now = _dump()
    for pair in sorted(added | removed):
        wanted = pair in removed
        if (pair in now.links) != wanted and _same_ports(before, now, [pair]):
            try:
                _link(pair, wanted)
            except RuntimeError:
                pass  # Continue restoring the other channels and verify all below.
    _verify(before, removed, added)


def edit(objects, source, target=None, old=None, media="audio"):
    """Add source→target, delete source→old, or move only this one cable."""
    graph = _Graph(objects)
    if source == target or media not in ("audio", "video"):
        raise RuntimeError("Incompatible connection")
    if target == old:
        return objects
    # The previous target and its converter stay available until the new path
    # has been checked. Reject stale registry ids before touching any links.
    created = None
    added, removed = set(), set()
    try:
        desired = set()
        if target is not None:
            desired = _desired(graph, source, target, media)
            if desired is None:
                previous = graph
                graph = _start_converter(previous, source, target)
                created = graph.converters[source, target][0]
                if old is not None and not _same_ports(previous, graph, previous.cable(source, old)):
                    raise RuntimeError("The previous destination changed during the edit")
                desired = _desired(graph, source, target, media)
        drop = graph.cable(source, old) if old is not None else set()
        if target is not None:
            drop.update(graph.cable(source, target) - desired)
        if not drop and _healthy(graph, desired):
            return graph.objects
        if not _same_ports(graph, _dump(), desired | drop):
            raise RuntimeError("Ports changed, please try again")
        for pair in sorted(desired - graph.links.keys()):
            added.add(pair)
            _link(pair, True)
        if drop and desired:
            _verify(graph, desired, set())
        for pair in sorted(drop):
            removed.add(pair)
            _link(pair, False)
        now = _verify(graph, desired, drop)
    except RuntimeError as error:
        try:
            if added or removed:
                _restore(graph, added, removed)
        except RuntimeError:
            raise RuntimeError(f"{error}. Some links could not be restored.") from error
        finally:
            if created is not None:
                _destroy(graph, created)
        raise
    if (source, old) in graph.converters:
        _destroy(graph, graph.converters[source, old][0])
        now = _dump()
    return now.objects
