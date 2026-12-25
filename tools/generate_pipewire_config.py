"""Generate the original two-output PipeWire configuration into a staging directory."""

import argparse
import json
from pathlib import Path


VOICE_PORTS = ("in", "out", "noise", "gate", "threshold", "compress", "level", "ratio", "limit", "ceiling")
VOICE_DEFAULTS = (0, 0, 1, 1, -40, 1, -18, 3, 1, -1)
MAXWELL = "usb-Audeze_LLC_Audeze_Maxwell_XBOX_Dongle_0000000000000000-00."
OUTPUTS = (
    ("maxwell", MAXWELL + "analog-stereo"),
    ("spdif", "usb-Generic_USB_Audio-00.HiFi__SPDIF__sink"),
)
EQ_FREQUENCIES = (31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, 16000)


def voice_port(index, symbol):
    direction = "Output" if index == 1 else "Input"
    kind = "Audio" if index < 2 else "Control"
    port = (
        f'[ a lv2:{direction}Port, lv2:{kind}Port ; lv2:index {index} ; '
        f'lv2:name "{symbol}" ; lv2:symbol "{symbol}"'
    )
    if index >= 2:
        minimum = -80 if index in (4, 6, 9) else 0
        maximum = 20 if index == 7 else 1
        port += f" ; lv2:default {VOICE_DEFAULTS[index]} ; lv2:minimum {minimum} ; lv2:maximum {maximum}"
    return port + " ]"


def voice_manifest():
    prefix = (
        "@prefix lv2: <http://lv2plug.in/ns/lv2core#> .\n"
        "@prefix doap: <http://usefulinc.com/ns/doap#> .\n"
        '<urn:local:routevoice> a lv2:Plugin ; doap:name "Voice" ; lv2:binary <voice.so> ; lv2:port '
    )
    ports = (voice_port(index, symbol) for index, symbol in enumerate(VOICE_PORTS))
    return prefix + ",\n".join(ports) + " ."


def filter_chain(name, title, nodes, links, capture, playback, position=("FL", "FR")):
    args = {
        "node.description": title,
        "media.name": title,
        "audio.position": position,
        "audio.channels": len(position),
        "audio.rate": 48000,
        "filter.graph": {"nodes": nodes, "links": links},
    }
    for key, props, suffix in (("capture", capture, "_in"), ("playback", playback, "_out")):
        args[key + ".props"] = {
            "node.name": name + suffix,
            "node.dont-fallback": True,
            "node.linger": True,
            "node.passive": True,
            "node.link-group": name,
            **props,
        }
    return {"name": "libpipewire-module-filter-chain", "args": args}


def channel_sink(name, title):
    return {
        "factory": "adapter",
        "args": {
            "factory.name": "support.null-audio-sink",
            "node.name": name,
            "node.description": title,
            "media.class": "Audio/Sink",
            "audio.position": ["FL", "FR"],
            "monitor.channel-volumes": True,
            "priority.session": 500,
        },
    }


def equalizer():
    nodes = [{"type": "builtin", "name": "pre", "label": "linear", "control": {"Mult": 1.0, "Add": 0.0}}]
    links = [{"output": "pre:Out", "input": "b0:In"}]
    for index, frequency in enumerate(EQ_FREQUENCIES):
        nodes.append({
            "type": "builtin",
            "name": f"b{index}",
            "label": {0: "bq_lowshelf", 9: "bq_highshelf"}.get(index, "bq_peaking"),
            "control": {"Freq": frequency, "Q": 0.707 if index in (0, 9) else 1.414, "Gain": 0},
        })
        if index:
            links.append({"output": f"b{index - 1}:Out", "input": f"b{index}:In"})
    return nodes, links


def generate(output_dir):
    config = Path("/usr/share/pipewire/filter-chain.conf").read_text().replace("log.level        = 0", "log.level = 2")
    objects = []
    modules = []
    for title in ("Game", "Chat", "Media", "Aux"):
        sink = "bus_" + title.lower()
        objects.append(channel_sink(sink, title))
        for tag, target in OUTPUTS:
            nodes, links = equalizer()
            modules.append(filter_chain(
                f"{sink}_{tag}",
                f"{title} · {tag.upper()}",
                nodes,
                links,
                {"target.object": sink, "stream.capture.sink": True},
                {"target.object": "alsa_output." + target},
            ))

    modules.append(filter_chain(
        "voice", "Voice Mic",
        [{"type": "lv2", "name": "mic", "plugin": "urn:local:routevoice",
          "control": dict(zip(VOICE_PORTS[2:], VOICE_DEFAULTS[2:]))}],
        [],
        {"target.object": "alsa_input." + MAXWELL + "mono-fallback"},
        {"media.class": "Audio/Source", "node.passive": False},
        ("MONO",),
    ))

    bundle = output_dir / "lv2" / "voice.lv2"
    bundle.mkdir(parents=True, exist_ok=True)
    (bundle / "manifest.ttl").write_text(voice_manifest())
    (output_dir / "matrix.conf").write_text(config.rsplit("]", 1)[0] + json.dumps(modules, indent=2)[1:])
    (output_dir / "10-channels.conf").write_text("context.objects = " + json.dumps(objects, indent=2))


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="This baseline generator omits the installed A2 Stream routes.",
    )
    parser.add_argument("output_dir", type=Path, help="Directory for the generated files")
    generate(parser.parse_args().output_dir)


if __name__ == "__main__":
    main()
