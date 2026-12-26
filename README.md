# Audio Matrix

Audio Matrix mixes the Game, Chat, Media, and Aux buses into two selectable physical outputs and an A2 stream output. The Qt panel also controls the Voice Mic filter.

## Nodes

Open **Nodes** beside Mixer to follow live PipeWire connections. Applications that feed the same bus share a compact card. Each row still has its own cable. The microphone and video lanes appear when their devices or apps are available.

| Action | Control |
| --- | --- |
| Add a destination | Drag from the round socket on the right of a row to a compatible input on the left of another row. |
| Move one connection | Drag the cable itself onto a new input. Drop on empty space or press Esc to cancel. |
| Disconnect one route | Select its cable and press Delete or use **Disconnect**. Right-click a shared node to choose a specific connection. |
| Toggle a mix send | Click its A0, A1 or A2 row. Mixer and Nodes use the same saved switch. |
| Find a device or route | Press Ctrl+K and type a name. Enter locates the next match. |
| Navigate | Drag empty space to pan. Ctrl+wheel zooms around the pointer. **Fit** or F shows the whole graph. |
| Arrange cards | Drag a card by its body. **Auto arrange** resets the saved positions without changing the audio. |

One cable carries the entire stream. Speakers are matched by position, including side and rear 5.1 layouts. Mono is centered and stereo stays on the front pair of a surround bus. Direct routes to narrower layouts use a PipeWire downmix. The twelve built-in sends retain their own EQ and spatial processing. Turning off a send leaves its processing chain available. Direct app-to-device connections bypass that chain.

The Voice Mic processor uses one physical input. A cable from a raw hardware microphone to an app bypasses Voice Mic processing and the F22 microphone mute. Video cables connect compatible existing PipeWire streams. Start screen sharing in the app first. If the share is replaced or a saved source is ambiguous, reconnect it explicitly to avoid sending the wrong window.

### Saved routes

Nodes saves external connections and deliberate removals in `~/.config/LocalAudio/Nodes.json`. The defaults service checks these choices when apps or devices return, including when the panel is closed. An unplugged device does not erase its saved routes. A second patchbay enforcing conflicting connections can interfere with restoration. Card positions live in `~/.config/LocalAudio/Nodes.conf`. Mixer sends and the Voice Mic input use their existing settings.

The graph needs Python 3, `stdbuf`, `pw-dump`, `pw-link`, `pw-cli`, `pw-loopback` and the existing PulseAudio tools. If upgrading an already running installation, reopen the rebuilt panel and reload the defaults helper with `systemctl --user restart audio-matrix-defaults.service` or log in again. The helper runs independently of the filter service.

To test routing on a private PipeWire server, run `python3 tests/patchbay_integration.py`. It uses simulated sources and sinks, checks the actual audio samples after downmixing, and exercises video when GStreamer and the PipeWire plugin are available.

## Mixer

Click a channel header to choose applications or devices. A2 is the fixed stream output. The power button mutes the whole playback channel without changing its three route settings. The next three icons follow A0, A1 and A2 in order. Hover for the destination. An open route uses the theme accent. A muted route has a slashed icon and a red or pink light.

Tap **F22** to select and outline Game. Further taps cycle through Chat, Media, Aux, A0, A1 and A2, then back to Game. Once a strip is selected, **F23** lowers its gain by 1 dB and **F24** raises it by 1 dB. Hold **F22** for half a second to toggle the Voice Mic mute.

On KDE Plasma, the shortcuts work across apps while Audio Matrix is running. Plasma briefly shows the selected channel when the mixer is in the background. When you adjust Game, Chat, Media or Aux, Plasma shows its standard volume bar for the system's default output and a named volume bar for the other channels. Holding F22 shows the new Voice Mic mute state. Builds without KDE Frameworks GlobalAccel, or sessions without the KDE shortcut service, use the shortcuts while the panel has focus.

Some KDE keyboard layouts map the physical F22 and F23 keys to touchpad shortcuts. If KDE intercepts them, **Use F13-F24 as usual function keys** in the advanced keyboard options (`fkeys:basic_13-24`) maps those keys to F22 and F23.

The thin markers show held peaks. Each number below a meter tracks its live level in dBFS. A0 and A1 show the signal after their individual output faders. Muting an output or dragging its fader below −60 dB to the bottom stop clears both the live level and held peak. Hover over a fader to see its gain, or double-click to reset to 0 dB (unity gain). Only the microphone goes above 0 dB. Its maximum is 1.33 times the signal amplitude, displayed as +2.5 dB. This boost follows the limiter, so loud signals can clip.

### Themes and HDR indicators

Choose **Settings → Theme** and click **Save** to switch between Original, Tokyo Night, Gruvbox, Midnight Violet and Carbon Dark. Carbon Dark uses a true-black background, light text and subdued controls. Its meters fade from dark to light gray, with amber and red near the top.

**Settings → Meter refresh** uses the window’s display refresh rate by default. Choose a fixed rate to override it on all displays. The Mixer, Nodes, EQ spectrum and speaker rings share this setting. Numeric meter readouts update about eight times per second.

On KDE Wayland, the panel uses the active screen's HDR setting for the lit meter segments, peak markers, fader lines and button lights. The rest of the interface stays in SDR. Launch with `MATRIX_DISABLE_HDR=1 ./panel` to use only the Qt renderer.

The optional HDR build uses C++20, Qt 6.10 or later with matching private GUI headers, KF6Screen, Wayland client libraries, wayland-scanner and the color management, single pixel buffer and viewporter protocols. Rebuild after upgrading Qt because the native Wayland window interface uses private headers. Configure with `-DMATRIX_HDR=OFF` to omit this integration.

## Source layout

| Path | Responsibility |
| --- | --- |
| `src/panel/main.cpp` | Panel startup, single-instance window, and the service's `--restore` entry point |
| `src/panel/mixer_widget.cpp` and `filter_pages.cpp` | Mixer, EQ, and Voice Mic controls and display |
| `src/panel/nodes_page.cpp`, `nodes_graph.cpp` and `nodes_canvas.cpp` | Live graph updates, compact placement, cable editing and meters |
| `routing/patchbay.py` and `patch_engine.py` | PipeWire discovery, saved routing choices, speaker matching and verified link changes |
| `src/panel/channel_strip.cpp` and `hdr_peaks.cpp` | Painted controls, meters and optional Wayland HDR indicators |
| `src/panel/audio_session.cpp` | Live endpoints, volumes, mutes, application routing, and meter streams via PulseAudio |
| `src/panel/output_devices.cpp` | Panel client for listing and switching A0/A1 devices |
| `src/panel/filter_settings.cpp` | Saved filter settings and the PipeWire commands that apply them |
| `src/panel/spatial_*.h` and `spatial_preview.cpp` | Speaker editor, saved layouts, filter design and local listening tests |
| `src/spatial.h` | Real-time stereo analysis, spatial rendering and speaker peaks |
| `src/voice/voice_plugin.cpp` | LV2 playback processing and microphone noise suppression |
| `routing/` | Output switching and default links when PipeWire ports appear |
| `tools/generate_pipewire_config.py` | Generator for the original two-output graph |
| `backups/` | Previous working snapshots and the original PipeWire config |

When a user switches A0 or A1, the panel calls the output switcher. The switcher updates `matrix.conf`, moves the corresponding live streams, and verifies the result. If the change fails, it restores the config and reloads the service. EQ, preamp, route mutes, and Voice Mic settings live in the existing `~/.config/LocalAudio/Mixer.ini`. Both the GUI and `panel --restore` use the same filter settings code.

## Build the panel

Use CMake with a C++17 compiler, Qt 6 Widgets and Network, libmysofa and libpulse development files. The build uses FFmpeg and the `Front_Center.wav` reference from alsa-utils for the listening scene.

Install the KDE Frameworks 6 GlobalAccel development package to enable KDE global shortcuts.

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

Open **Game**, **Chat**, **Media** or **Aux**, choose A0, A1 or A2 and turn on **Spatial audio**. Each of the twelve routes has its own settings. Microphone input and applications that play directly to a device are unaffected.

**Headphones** uses measured MIT KEMAR ear responses. **Speakers** uses stereo balance, arrival time, tone and reflections to suggest depth on a pair of speakers. Both produce stereo before the route gain and EQ. The main sound arrives after 64 samples (1.33 ms at 48 kHz) with spatial processing enabled. Turning it off restores the original stereo fold.

- Drag a speaker or select it and edit its angle and distance. Hold Shift while dragging to change only the angle or Ctrl for distance. Arrow keys make small adjustments, and Shift increases the step to five.
- **Mirror left and right** links the selected pair. Linking copies the selected speaker’s settings to its partner. Center and LFE keep fixed directions.
- **Overall distance** changes room reflections and moves every speaker, remembering individual offsets even at a travel limit. Below 45, each speaker moves toward a more direct sound with less spill into the opposite ear and a little more vocal presence. At Near, even Immersion adds very little background ambience. **Match all distances** clears the offsets. **Reset spatial** restores the default layout and tuning while keeping the mode.
- Move **Tuning** toward Performance for focused cues or Immersion for more room sound and wider stereo ambience. The processor draws ambience from sustained stereo differences and reduces it when center, LFE, rear or side tracks become active. Native surround takes priority across all apps sharing that virtual channel.
- The rings measure each speaker’s stronger left or right peak after spatial filtering and route gain, before EQ. The shared room return is separate. Linked speakers still have independent readings. The EQ analyzer below shows the combined post-EQ signal.

### Listening tests

Choose a single speaker, 360° rotation, or the stereo and 7.1 versions of the same eight-second scene. Switch scenes during playback to compare the centered voice, rain and footsteps at the same point in time. The single-speaker and rotation tests suppress adaptive upmixing.

Tests use a separate renderer connected directly to the selected A0 or A1 device. They follow that device’s volume and mute, bypass the route mute and EQ, and stay out of Audio Matrix’s A2 stream and EQ analyzer. A recorder capturing the physical device can still hear them. The rings show preview levels during playback. Changing tabs, routes or devices stops playback. A2 retains spatial processing and live meters with tests disabled.

### Installation and checks

Keep `10-channels.conf` under `~/.config/pipewire/pipewire.conf.d/` and `MIT_KEMAR_normal_pinna.sofa` under `/usr/share/libmysofa/`. Without this file, a saved headphone route keeps its preference and bypasses spatial processing until the data is available or Speakers is selected. Install the panel, restore executable and plugin together. They use `matrix-eq-v5` in the user runtime directory. Restart `audio-matrix.service` to reload the plugin and `audio-matrix-defaults.service` to load the updated port matching if that helper is running.

Run the isolated checks with Qt Test installed. The LV2 check also requires the voice target.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
python3 -m unittest discover -s tests
```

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
