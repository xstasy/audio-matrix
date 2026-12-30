# Music reactions over a local socket

Connect to `$XDG_RUNTIME_DIR/audio-matrix-visuals-v1.sock` using a Unix stream socket while the controller runs. This interface is for local programs under your user account. It works in the tray. Open one connection per source, send one UTF-8 JSON line under 4096 bytes within three seconds and read until disconnect.

```json
{"op":"subscribe","version":1,"source":"media","feeds":["beat","levels","spectrum"]}
```

Pick `aux`, `media` or `mix`. The mix averages Aux and Media at fixed half gain each. Analysis ignores nonzero mixer faders. Mute, zero and missing channels contribute silence. The microphone is never selected. The last disconnect releases analysis for that source.

Each response starts with a 4-byte unsigned little-endian **JSON length**, then that many bytes of UTF-8 JSON, then exactly `bytes` bytes of binary payload. Read in a loop because a read can split a message. An `error` header ends the connection. Each update includes version, source, sequence and a Linux monotonic timeMs. Expect about 59 updates per second. Reconnect on EOF. Slow readers with more than 128 KiB queued are disconnected to protect playback.

- `beat` provides bpm, count (beats since lock), phase (fraction of a beat), confidence and hit (fast transient envelope). Treat zero confidence as unlocked. Predict progress from the timestamp between frames.
- `levels` provides level, bass, mid and high, each in [0,1].
- `spectrum` adds bands and two arrays of that length in the payload, left then right, normalized float32 little-endian levels spaced logarithmically from 20 Hz through 20 kHz.
