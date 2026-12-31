# Music reactions over a local socket

Connect to `$XDG_RUNTIME_DIR/audio-matrix-visuals-v1.sock` using a Unix stream socket while the controller runs. This interface is for local programs under your user account. It works in the tray. Open one connection per source, send one UTF-8 JSON line under 4096 bytes within three seconds and read until disconnect.

You can start or keep a subscription while the visualizer is hidden. Hiding or restoring the picture leaves the connection, sample positions and sharing permissions intact. Quitting or updating the controller closes the connection. Reconnect and subscribe again when the controller restarts.

```json
{"op":"subscribe","version":1,"source":"media","feeds":["beat","levels","spectrum"]}
```

Pick `aux`, `media` or `mix`. The mix averages Aux and Media at fixed half gain each. Analysis ignores nonzero mixer faders. Mute, zero and missing channels contribute silence. The microphone is never selected. The last disconnect releases analysis for that source.

Each response starts with a 4-byte unsigned little-endian **JSON length**, then that many bytes of UTF-8 JSON, then exactly `bytes` bytes of binary payload. Read in a loop because a read can split a message. An `error` header ends the connection. Each update includes version, source, sequence and a Linux monotonic timeMs. Expect about 59 updates per second. Reconnect on EOF. Slow readers with more than 128 KiB queued are disconnected to protect playback.

- `beat` provides bpm, count (beats since lock), phase (fraction of a beat), confidence and hit (fast transient envelope). Treat zero confidence as unlocked. Predict progress from the timestamp between frames.
- `levels` provides level, bass, mid and high, each in [0,1].
- `spectrum` adds bands and two arrays of that length in the payload, left then right, normalized float32 little-endian levels spaced logarithmically from 20 Hz through 20 kHz.

## Audio access

Enable **Settings → Share Aux and Media audio samples with local programs** and save to allow recording. The default is off. Disabling it cuts off existing sample subscriptions. Clients with queued data may disconnect, others receive an event named `samplesDisabled`. Reconnect after enabling. Analysis alone needs no permission switch.

When requested together the payload order is spectrum, waveform, PCM, all little-endian float32. Audio is stereo at 48 kHz.

- `waveform` supplies waveFrames (512) samples on the left and then the same number on the right. Snapshots can overlap or skip samples.
- `pcm` supplies frames interleaved left/right pairs from the capture buffers. A nonempty block includes first (monotonic sample position) and gap (first block or discontinuity). Check positions as well. Idle sources may have zero frames. Mix timing uses the monitor arrival clocks and is approximate.

## Guitar and singing

Request `guitar` or `vocals` to start a shared local recognition worker for that source. This works with sample sharing off. Check `recognition` before consuming results. While warming, stale or unavailable, continue using the beat clock. When ready, each requested object includes `present`, `confidence`, `intensity` and `attackMs`. All timestamps use the same clock as the header. `cueMs` dates the latest estimate. A new nonzero `attackMs` identifies a distinct attack. Ignore repeated IDs and late events.

These are estimates for animation. The model learns separate activity and level estimates from short windows of sound. It can report both parts together. It does not produce isolated recordings or phonemes. Other instruments can fool it, particularly on dense mixes or distorted guitar. The 20 ms analysis step and smoothing trade onset precision for stable poses.

### Training data

The bundled model is trained on power spectra from excerpts, including a distorted guitar augmentation, mixed with each other and synthetic drums and tones. It runs locally on the CPU. The training recordings are not distributed with the app.

- [GuitarSet](https://zenodo.org/records/3371780) by Qingyang Xi, Rachel M. Bittner, Johan Pauwels, Xuzhou Ye and Juan P. Bello. Use audio_mono-mic.zip as guitar.zip.
- [VocalSet](https://zenodo.org/records/1203819) by Julia Wilkins, Prem Seetharaman, Alison Wahl and Bryan Pardo. Use VocalSet11.zip as vocals.zip.

Both datasets use [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Place the archives in build/cue-data and run `tools/train_music_cues.py` as described in the script. Copy music_cues.f32 from that directory into src/panel to replace the weights. Evaluation holds out player 05 and singers female1 and male4. The training report measures activity on generated mixtures, not attack accuracy on commercial recordings.

## Read a dance feed in Python

This example uses only the standard library. Run it in the same login session as Audio Matrix.

```python
import json, os, socket, struct

with socket.socket(socket.AF_UNIX) as client:
    client.connect(os.path.join(os.environ["XDG_RUNTIME_DIR"], "audio-matrix-visuals-v1.sock"))
    request = dict(version=1, op="subscribe", source="media", feeds=["beat", "levels", "guitar", "vocals"])
    client.sendall(json.dumps(request).encode() + b"\n")
    with client.makefile("rb") as stream:
        while prefix := stream.read(4):
            frame = json.loads(stream.read(struct.unpack("<I", prefix)[0]))
            if "error" in frame:
                raise RuntimeError(frame["error"])
            if frame["confidence"] > 0.3:
                cycle = (frame["count"] % 2 + frame["phase"]) / 2
                print(frame["bpm"], cycle, frame["bass"], frame.get("guitar"))
```
