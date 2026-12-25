# Audio Matrix

Audio Matrix mixes the Game, Chat, Media, and Aux buses into two selectable physical outputs and an A2 stream output. The Qt panel also controls the Voice Mic filter.

## Mixer

Click a channel header to choose applications or devices. A2 is the fixed stream output. The power button mutes the whole playback channel without changing its three route settings. The next three icons follow A0, A1 and A2 in order. Hover for the destination. An open route uses the theme accent. A muted route has a slashed icon and a red or pink light.

The thin markers show held peaks. Each number below a meter tracks its live level in dBFS. Hover over a fader to see its gain, or double-click to reset to 0 dB. Only the microphone goes above 0 dB. Its maximum is 1.33 times the signal amplitude, displayed as +2.5 dB. This boost follows the limiter, so loud signals can clip.

### HDR indicators

Original, Tokyo Night, Gruvbox and Midnight Violet each set the mixer icons, dividers, fader lines, meter gradients and indicator colors. On KDE Wayland, the panel uses the active screen's HDR setting for the lit meter segments, peak markers, fader lines and button lights. The rest of the interface stays in SDR. Launch with `MATRIX_DISABLE_HDR=1 ./panel` to use only the Qt renderer.

The optional HDR build uses C++20, Qt 6.10 or later with matching private GUI headers, KF6Screen, Wayland client libraries, wayland-scanner and the color management, single pixel buffer and viewporter protocols. Rebuild after upgrading Qt because the native Wayland window interface uses private headers. Configure with `-DMATRIX_HDR=OFF` to omit this integration.

## Source layout

| Path | Responsibility |
| --- | --- |
| `src/panel/main.cpp` | Panel startup, single-instance window, and the service's `--restore` entry point |
| `src/panel/mixer_widget.cpp` and `filter_pages.cpp` | Mixer, EQ, and Voice Mic controls and display |
| `src/panel/channel_strip.cpp` and `hdr_peaks.cpp` | Painted controls, meters and optional Wayland HDR indicators |
| `src/panel/audio_session.cpp` | Live endpoints, volumes, mutes, application routing, and meter streams via PulseAudio |
| `src/panel/output_devices.cpp` | Panel client for listing and switching A0/A1 devices |
| `src/panel/filter_settings.cpp` | Saved filter settings and the PipeWire commands that apply them |
| `src/voice/voice_plugin.cpp` | LV2 microphone processing with RNNoise |
| `routing/` | Output switching and default links when PipeWire ports appear |
| `tools/generate_pipewire_config.py` | Generator for the original two-output graph |
| `backups/` | Previous working snapshots and the original PipeWire config |

When a user switches A0 or A1, the panel calls the output switcher. The switcher updates `matrix.conf`, moves the corresponding live streams, and verifies the result. If the change fails, it restores the config and reloads the service. EQ, preamp, route mutes, and Voice Mic settings live in the existing `~/.config/LocalAudio/Mixer.ini`. Both the GUI and `panel --restore` use the same filter settings code.

## Build the panel

Use CMake with a C++17 compiler, Qt 6 Widgets and Network, and libpulse development files.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target panel
```

The pinned Audio Matrix launcher runs `build/panel` directly. CMake links the routing helpers into the build directory. After rebuilding, close any open mixer and launch it again. Clicking the launcher while the panel is running brings the existing instance forward.

The user service still runs the root `panel --restore`. To update that separate binary, stage a copy in this directory and rename it over the installed binary.

```sh
install -m 755 build/panel .panel-next
mv -T .panel-next panel
```

The `voice` build target requires LV2 and RNNoise development files and produces `build/voice.so`. PipeWire loads the installed plugin from `lv2/voice.lv2/`.

The root Python entry points `outputs.py` and `route-defaults.py` link to their source in `routing/`. The root `matrix.conf` is the live routing graph and includes all four A2 Stream routes. The generator accepts an output directory for the old two-output graph. Use a staging directory because that graph omits A2.

## Parametric EQ and noise suppression

Build both targets with `cmake --build build`. Install the matching panel, voice.so and LV2 manifest together with matrix.conf. Restart audio-matrix.service after updating the plugin and reopen the panel. The 48 kHz plugin uses a private session file in XDG_RUNTIME_DIR to exchange settings and short post-EQ sample windows with the panel. The analyzer requests samples only for the visible editor.

Each channel has three independent EQs. The legacy maxwell, spdif and stream keys still identify A0, A1 and A2. The editor imports the original ten gains and preamp until the first edit. Each EQ supports 1–16 bands. Output names and icons use the PulseAudio endpoint name in LocalAudio/Display settings. Changing a hardware profile may create a new endpoint.

The optional Linux x86-64 [DeepFilterNet 0.5.6 LADSPA release](https://github.com/Rikorose/DeepFilterNet/releases/tag/v0.5.6) goes in lv2/voice.lv2/deep.so. Use libdeep_filter_ladspa-0.5.6-x86_64-unknown-linux-gnu.so, SHA256 2ca3205c2911d389604a826a240e745597d50252b5cab81c8248252b335e2236. The plugin keeps both engines warm while processing the microphone. If the library cannot load, RNNoise stays available. The engines have different buffering delays.

Run the DSP check in a separate runtime directory to avoid touching live settings.

```sh
g++ -std=c++17 -O2 tests/processing.cpp -o build/processing -lrnnoise -pthread -ldl
XDG_RUNTIME_DIR="$(mktemp -d)" build/processing "$PWD/lv2/voice.lv2/"
```

Hover over an EQ dot and drag either side handle outward to widen the band or inward to narrow it. You can also scroll over the dot or enter Q in the band table. Dragging the center changes frequency and gain.

On Game, Chat, Media or Aux, right-click the graph or a band row to copy EQ, spatial settings or both. Choose the destination channel to replace its settings for the same output. For example, copying Game A1 to Chat changes only Chat A1. EQ includes the preamp and bypass state. Routing, mutes and volume stay unchanged.

## Spatial audio

Build the panel with libmysofa and install the MIT KEMAR normal pinna SOFA file under /usr/share/libmysofa. Install 10-channels.conf under ~/.config/pipewire/pipewire.conf.d/ alongside the matching matrix.conf, LV2 manifest, plugin and panel. The session transport uses matrix-eq-v4.

Game, Chat, Media and Aux accept FL, FR, FC, LFE, RL, RR, SL and SR. Each route renders to stereo before EQ. With spatial processing disabled, surround sources fold into stereo. With it enabled, adjust distance and tuning for all eight channels together using the sliders. Headphone mode uses binaural filters. Speaker mode uses stereo panning. Each channel and output pair saves a separate layout. Stereo sources only drive the channels supplied by the application and audio server.

## Audio Recovery

Enable the independent watchdog from the installed project directory.

```sh
systemctl --user enable --now "$PWD/routing/audio-matrix-recovery.service"
journalctl --user -u audio-matrix-recovery.service -f
```

Settings → Audio Recovery controls automatic Discord recovery and full audio restarts.
Both default to enabled and take effect on Save. The service checks health every
20 seconds. Only new Discord renderer crashes, Discord core dumps for this user,
or manual requests trigger recovery. Attempts share a two-minute cooldown.
A manual request restarts the sharing portals even when the graph looks healthy.
Full recovery can interrupt all audio. Start screen sharing again in Discord afterwards.

Microphone switching waits for the live route to settle before saving. If that
fails, the panel offers to reload just the Audio Matrix filters and retry.
The route helper skips automatic microphone repair during a switch.

Run the simulated recovery and microphone tests with
`python3 -m unittest discover -s tests`.
