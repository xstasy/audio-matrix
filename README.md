# Audio Matrix

Audio Matrix mixes the Game, Chat, Media, and Aux buses into two selectable physical outputs and an A2 stream output. The Qt panel also controls the Voice Mic filter.

## AppImage

[Download an AppImage](https://github.com/xstasy/audio-matrix/releases/latest) for your Linux architecture or build one locally, then make it executable and open it. On a system without FUSE, run it with `--appimage-extract-and-run`. See the [changelog](CHANGELOG.md) for changes and compatibility notes.

```sh
chmod +x ./Audio-Matrix-example.AppImage
./Audio-Matrix-example.AppImage
```

On first launch the AppImage adds **Audio Matrix** to your applications menu and installs and starts the Audio Matrix user services. The menu opens a saved copy of the AppImage, so you can move or delete the download. The filter service creates Game, Chat, Media, Aux and A2 Stream in the running PipeWire session. It ships its own DSP plugin, headphone spatial data and native C++ helper. A fresh setup needs a running PipeWire session with WirePlumber, the PipeWire PulseAudio server and command-line tools (including `/usr/bin/pacat`), and systemd user services. The installer also sets up [Discord system audio through A2](#discord-screen-audio-through-a2).

The services use a persistent copy of the backend under `~/.local/share/audio-matrix/appimage` or the equivalent `XDG_DATA_HOME` location. The first launch selects the default hardware output for A0 when available. Choose A1 and the Voice Mic input in the panel. The writable `matrix.conf` is stored in the same directory. Run the AppImage with `--install-services` to set up the services without opening the panel, or with `--install-desktop` to register just the shortcut. During an upgrade, `--install-services --defer-audio-restart` updates the watchdog immediately and lets the running filters and saved-route helper use the new release on their next restart.

To package a release, install the panel build dependencies, LV2, RNNoise and OpenSSL development files, libmysofa's KEMAR data, Qt 6's `qmake6`, platform plugins and OpenSSL backend, `rsvg-convert`, [linuxdeploy](https://github.com/linuxdeploy/linuxdeploy/releases) and [appimagetool](https://github.com/AppImage/appimagetool/releases). Use a build system with the oldest glibc and CPU baseline you intend to support. Install Qt Wayland development files and plugins on the build system to include native Wayland support.

```sh
LINUXDEPLOY=/path/to/linuxdeploy APPIMAGETOOL=/path/to/appimagetool tools/build_appimage.sh
```

The script writes to `build/release` by default and records the build host's glibc version and any required x86 ISA level in the filename. Set `APPIMAGE_RUNTIME` to a local [Type 2 runtime](https://github.com/AppImage/type2-runtime/releases) to package without a network lookup. Set `AUDIO_MATRIX_VERSION` to override the Git-derived version.

The AppImage uses the host's `libpipewire-0.3.so.0` so the routing helper can find the matching PipeWire and SPA modules across distributions. The build fails if the library ends up in the bundle.

## Nodes

Open **Nodes** beside Mixer to follow live PipeWire connections from **Applications** through **Buses & sends** to **Outputs** and **Consumers**. Apps appear automatically, including streams without an assigned bus. Apps on the same bus share a card and keep their own sockets. Microphone and video lanes appear when their devices or apps are available.

Select a bus to highlight its inputs and enabled sends. The route summary appears above the recording apps in a wide window. It moves to the footer in narrow windows or when a card occupies that space. Pin a bus to keep its destinations and meters in view while inspecting another route. Unpin it to follow the selection again. The footer identifies the current selection even when a different bus is pinned.

The stereo meters on an output show its combined signal. Each summary meter shows just that bus’s send, using the stronger stereo peak after its effects and before the output fader and mute. An empty meter means silence, a dash means no recent samples, and **Offline** means an endpoint is unavailable. Game stays blue, Chat purple, Media green and Aux amber in every theme.

| Action | Control |
| --- | --- |
| Add a destination | Drag from the round socket on the right of a row to a compatible input on the left of another row. |
| Move one connection | Drag the cable itself onto a new input. Drop on empty space or press Esc to cancel. |
| Disconnect one route | Select a cable, an enabled destination label or a summary row. Press Delete or Backspace, or click **Disconnect**. A bus selection alone cannot disconnect anything. Right-click a shared socket to choose a specific connection. |
| Toggle a mix send | Click the switch beside A0, A1 or A2. Mixer and Nodes share that setting. |
| Record a bus directly | Drag from the monitor socket on the divider inside the bus card to a recording app. |
| Find a device or route | Press Ctrl+K and type a name. Enter locates the next match. |
| Hide an unused node | Right-click an unconnected row and choose **Hide**. The node reappears while connected. |
| Restore hidden nodes | In **Settings → Nodes**, check **Restore hidden nodes on save** and click **Save**. Saved positions and routes stay intact. |
| Navigate | Drag empty space to pan. Ctrl+wheel zooms around the pointer. Click the zoom percentage for actual size. **Fit**, F or 0 shows the whole graph. |
| Arrange cards | Drag a card by its body to snap to the grid or a nearby card on any side. Hold Shift for free placement. Esc cancels the drag. **Auto arrange** resets positions without changing the audio. |
| Move several cards | Ctrl+click each card to add or remove it, then drag any selected card. The card you grab controls snapping. An amber outline warns that a card overlaps another node or a heading. Dropping there cancels the whole move. Click empty space or press Esc after the drag to clear the selection. |
| Align sockets | Drag either card until the two sockets light up. For exact alignment, right-click the cable or its input and choose **Align input to output**. This moves the receiving card vertically if there is room. |

Microphones, cameras and other devices move independently. Cards share a grid so edges, centers and connected sockets can line up across different heights. The smaller grid steps appear while dragging. Moving or snapping cards never changes a connection.

EasyEffects has separate **Mic** and **Playback** cards. Read each chain from top to bottom. Each arrow represents a live connection that you can select or drag. Hover over a stage to reveal its side sockets, or drag the heading to move the whole card. Easy Effects Source remains a separate device with its own sockets.

One cable carries the entire stream. Speakers are matched by position, including side and rear 5.1 layouts. Mono is centered and stereo stays on the front pair of a surround bus. Direct routes to narrower layouts use a PipeWire downmix. The twelve built-in sends retain their own EQ and spatial processing. Turning off a send disconnects its monitor input while retaining its settings. Direct app-to-device connections bypass that chain.

The Voice Mic processor uses one physical input. A cable from a raw hardware microphone to an app bypasses Voice Mic processing and the F22 microphone mute. Video cables connect compatible existing PipeWire streams. Start screen sharing in the app first. If the share is replaced or a saved source is ambiguous, reconnect it explicitly to avoid sending the wrong window.

### Saved routes

Nodes saves external connections and deliberate removals in `~/.config/LocalAudio/Nodes.json`. The defaults service checks these choices when apps or devices return, including when the panel is closed. An unplugged device does not erase its saved routes. A second patchbay enforcing conflicting connections can interfere with restoration. Card positions and hidden nodes live in `~/.config/LocalAudio/Nodes.conf`. Mixer sends and the Voice Mic input use their existing settings.

The graph uses `stdbuf`, `pw-dump`, `pw-link`, `pw-cli`, `pw-loopback` and the PulseAudio command-line tools. If upgrading an already running source installation, reopen the rebuilt panel and reload the defaults helper with `systemctl --user restart audio-matrix-defaults.service` or log in again. The helper runs independently of the filter service.

With `BUILD_TESTING=ON`, run `ctest --test-dir build -R patchbay_integration --output-on-failure` to exercise routing on a private PipeWire server. The test uses simulated sources and sinks, checks the actual audio samples after downmixing, and exercises video when GStreamer and the PipeWire plugin are available.

## Mixer

Click a channel header to choose applications or devices. A2 is the fixed stream output. The power button mutes the whole playback channel without changing its three route settings. The next three icons follow A0, A1 and A2 in order. Hover for the destination. An open route uses the theme accent. A muted route has a slashed icon and a red or pink light.

Tap **F22** to select and outline Game. Further taps cycle through Chat, Media, Aux, A0, A1 and A2, then back to Game. Once a strip is selected, **F23** lowers its gain by 1 dB and **F24** raises it by 1 dB. Hold **F22** for half a second to toggle the Voice Mic mute.

On KDE Plasma, the shortcuts work across apps while Audio Matrix is running. Plasma briefly shows the selected channel when the mixer is in the background. When you adjust Game, Chat, Media or Aux, Plasma shows its standard volume bar for the system's default output and a named volume bar for the other channels. Holding F22 shows the new Voice Mic mute state. Builds without KDE Frameworks GlobalAccel, or sessions without the KDE shortcut service, use the shortcuts while the panel has focus.

Some KDE keyboard layouts map the physical F22 and F23 keys to touchpad shortcuts. If KDE intercepts them, **Use F13-F24 as usual function keys** in the advanced keyboard options (`fkeys:basic_13-24`) maps those keys to F22 and F23.

The thin markers show held peaks. Each number below a meter tracks its live level in dBFS. A0 and A1 show the signal after their individual output faders. Muting an output or dragging its fader below −60 dB to the bottom stop clears both the live level and held peak. Hover over a fader to see its gain, or double-click to reset to 0 dB (unity gain). Only the microphone goes above 0 dB. Its maximum is 1.33 times the signal amplitude, displayed as +2.5 dB. With the limiter on, the ceiling applies to Voice Mic sample peaks including this boost. Turning the fader down attenuates the limited signal.

### Output format

Click **A0** or **A1** and choose **Sample rate**. Leave **Auto** on to follow playback or pick a fixed rate for that device. Each entry shows the highest PCM precision available at that rate. The header tooltip and the menu show the current device format. An idle device has no verified active format.

Auto raises the rate when higher-rate audio joins the mix. It waits for all playback on that route to stop or pause before lowering the rate. When the source rate is unsupported, Auto uses the next higher rate or the device maximum. For example, 44.1 kHz music on the Maxwell USB dongle plays at 48 kHz. A rate change may briefly interrupt audio.

Unrelated outputs can run independently. Active shared buses or recording routes may require one processing rate. The mixer can convert at an output that needs a different rate. A 96 kHz hardware readout alone cannot establish that an app sent 96 kHz audio. The S/PDIF menu reflects the current system profile. A receiver and its active PCM path must both support the chosen format.

**Bit-perfect playback** reserves one output for one live stereo stream. Lower the hardware volume before starting. This mode bypasses software gain, EQ and spatial processing and temporarily removes the selected player from other routes, including A2. It checks the app stream, device rate, clock, gain and sample precision. An incompatible format or lost stream blocks playback. Use **End bit-perfect playback** to restore the previous connections. Select the player again if it opened a new stream. These checks cover the host audio path. They cannot verify how a player decoded a recording or what a wireless headset or receiver does internally.

The defaults helper runs the format controller even when the panel is closed. Preferences live in `~/.config/LocalAudio/Playback.ini`. The controller leaves the global PipeWire rate setting alone. For diagnostics, run `build/audio-matrix-helper formats info DEVICE` with a selected PipeWire output name.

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
| `src/panel/nodes_*` | Live graph updates, layout, cable editing, route summary and meters |
| `src/helpers/nodes.cpp` and `nodes_engine.cpp` | PipeWire discovery, saved routing choices, speaker matching and verified link changes |
| `src/panel/channel_strip.cpp` and `hdr_peaks.cpp` | Painted controls, meters and optional Wayland HDR indicators |
| `src/panel/audio_session.cpp` | Live endpoints, volumes, mutes, application routing, and meter streams via PulseAudio |
| `src/panel/output_devices.cpp` | Panel client for listing and switching A0/A1 devices |
| `src/panel/filter_settings.cpp` | Saved filter settings and the PipeWire commands that apply them |
| `src/panel/spatial_*.h` and `spatial_preview.cpp` | Speaker editor, saved layouts, filter design and local listening tests |
| `src/spatial.h` | Real-time stereo analysis, spatial rendering and speaker peaks |
| `src/voice/voice_plugin.cpp` | LV2 playback processing and microphone noise suppression |
| `src/helpers/` | Native routing, output switching, recovery and AppImage setup commands |
| `routing/audio-matrix-recovery.service` | Recovery watchdog unit for source installations |
| `routing/audio-matrix-discord.service`, `routing/discord-a2.lua`, `routing/90-discord-a2.conf` | A2 player and WirePlumber rules embedded in the helper |
| `backups/` | Previous working snapshots and the original PipeWire config |

When a user switches A0 or A1, the panel calls the output switcher. The switcher updates `matrix.conf`, moves the corresponding live streams, and verifies the result. If the change fails, it restores the config and reloads the service. EQ, preamp, route mutes, and Voice Mic settings live in the existing `~/.config/LocalAudio/Mixer.ini`. Both the GUI and `panel --restore` use the same filter settings code.

## Build the panel

Use CMake with a C++17 compiler, Qt 6 Widgets and Network, libmysofa, libpipewire-0.3 and libpulse development files. The build uses FFmpeg and the `Front_Center.wav` reference from alsa-utils for the listening scene.

Install the KDE Frameworks 6 GlobalAccel development package to enable KDE global shortcuts.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target panel
```

For a source installation, run `build/panel` directly. CMake builds `build/audio-matrix-helper` alongside it and links the writable `matrix.conf` into the build directory. After rebuilding, close any open mixer and launch it again. Launching the panel while it is running brings the existing instance forward.

The source installation's user service runs the root `panel --restore`. To update that separate binary, stage a copy in this directory and rename it over the installed binary.

```sh
install -m 755 build/panel .panel-next
mv -T .panel-next panel
```

The `voice` build target requires LV2 and RNNoise development files and produces `build/voice.so`. PipeWire loads the installed plugin from `lv2/voice.lv2/`.

For a source installation with a custom defaults service, set its `ExecStart` to the absolute path of `build/audio-matrix-helper` followed by `defaults`. Run `systemctl --user daemon-reload` after editing the unit.

To create a starter routing configuration in a staging directory, run `build/audio-matrix-helper make-config matrix.conf /path/to/staging/matrix.conf`.

## EQ presets and microphone processing

**Microphone** has one EQ. **Game**, **Chat**, **Media** and **Aux** each have independent EQs for A0, A1 and A2. All thirteen start **Flat** with 0 dB preamp. Upgrades retain existing settings, including the original ten gains and preamp. The legacy maxwell, spdif and stream keys still identify A0, A1 and A2.

Choose a **Preset** to load a copy of its bands and preamp into the selected EQ. Playback channels share a library of personal presets. The microphone has a separate library and two additional built-ins. **Recommended** rolls off rumble at 40 Hz and adds warmth. **Walkie Talkie** emphasizes the midrange. Their preamps are set to −5.5 dB and −10 dB respectively to leave room for the boosts. The graph shows the combined filter response before preamp gain.

Edits apply immediately and persist on the selected EQ. **Save as…** creates a personal preset. **Update** replaces a personal preset while leaving copies on other outputs alone. **Revert** reloads the saved preset. **Reset EQ** loads Flat. Built-ins are protected. Loading a preset leaves the EQ on/off switch, microphone effects, spatial settings and routing unchanged.

Each EQ supports 1–16 bands. Drag a dot to adjust frequency and gain. Drag either side handle outward to widen the band or inward to narrow it. You can also scroll over the dot or enter Q in the band table. A **Low cut** has a cutoff frequency and Q. Double-clicking its dot changes it to a flat peak band.

On Game, Chat, Media or Aux, right-click the graph or a band row to copy EQ, spatial settings or both. Choose the destination channel to replace its settings for the same output. For example, copying Game A1 to Chat changes only Chat A1. This explicit copy includes the EQ bypass state. Routing, mutes and volume stay unchanged.

For natural speech, try **RNNoise → Light**. It mixes in more of the original voice during speech and suppresses more noise between phrases. **Strong** uses the fully processed signal. The gate stays open briefly between syllables and fades out at the end of a phrase. The compressor uses a short RMS window and a soft knee. The limiter catches peaks after the EQ and microphone boost.

On Linux x86-64, selecting DeepFilterNet downloads and verifies the optional [DeepFilterNet 0.5.6 LADSPA release](https://github.com/Rikorose/DeepFilterNet/releases/tag/v0.5.6). The AppImage stores it as `deep.so` in its data directory. Source installations use `lv2/voice.lv2/deep.so`. RNNoise processes the mic while the download is pending, if the library fails to load or if the worker misses a frame. The two engines have different buffering delays.

### Updating and testing the filters

Build both targets with `cmake --build build`. Install the matching panel, voice.so and LV2 manifest together with matrix.conf. Restart audio-matrix.service after updating the plugin and reopen the panel. The playback plugin follows the active processing rate. Voice Mic stays at 48 kHz. The plugin uses a private session file in XDG_RUNTIME_DIR to exchange settings and short post-EQ sample windows with the panel. The analyzer requests samples only for the visible editor. The Nodes summary independently requests samples for up to three enabled, online sends while it is visible.

The microphone graph maps `playback.volumes` to `mic:volume` so the plugin receives the fader gain directly. The AppImage helper adds this mapping to the runtime graph for older installations without rewriting their saved configuration.

Output names and icons use the PulseAudio endpoint name in LocalAudio/Display settings. Changing a hardware profile may create a new endpoint.

Run the DSP check in a separate runtime directory to avoid touching live settings.

```sh
g++ -std=c++17 -O2 tests/processing.cpp -o build/processing -lrnnoise -pthread -ldl
XDG_RUNTIME_DIR="$(mktemp -d)" build/processing "$PWD/lv2/voice.lv2/"
```

## Spatial audio

Open **Game**, **Chat**, **Media** or **Aux**, choose A0, A1 or A2 and turn on **Spatial audio**. Each of the twelve routes has its own settings. Microphone input and applications that play directly to a device are unaffected.

**Headphones** uses measured MIT KEMAR ear responses. **Speakers** uses stereo balance, arrival time, tone and reflections to suggest depth on a pair of speakers. Both produce stereo before the route gain and EQ. The main sound arrives after about 1.33 ms (64 samples at 48 kHz) with spatial processing enabled. Turning it off restores the original stereo fold.

- Drag a speaker or select it and edit its angle and distance. Hold Shift while dragging to change only the angle or Ctrl for distance. Arrow keys make small adjustments, and Shift increases the step to five.
- **Mirror left and right** links the selected pair. Linking copies the selected speaker’s settings to its partner. Center and LFE keep fixed directions.
- **Overall distance** changes room reflections and moves every speaker, remembering individual offsets even at a travel limit. Below 45, each speaker moves toward a more direct sound with less spill into the opposite ear and a little more vocal presence. At Near, even Immersion adds very little background ambience. **Match all distances** clears the offsets. **Reset spatial** restores the default layout and tuning while keeping the mode.
- Move **Tuning** toward Performance for focused cues or Immersion for more room sound and wider stereo ambience. The processor draws ambience from sustained stereo differences and reduces it when center, LFE, rear or side tracks become active. Native surround takes priority across all apps sharing that virtual channel.
- The rings measure each speaker’s stronger left or right peak after spatial filtering and route gain, before EQ. The shared room return is separate. Linked speakers still have independent readings. The EQ analyzer below shows the combined post-EQ signal.

### Listening tests

Choose a single speaker, 360° rotation, or the stereo and 7.1 versions of the same eight-second scene. Switch scenes during playback to compare the centered voice, rain and footsteps at the same point in time. The single-speaker and rotation tests suppress adaptive upmixing.

Tests use a separate renderer connected directly to the selected A0 or A1 device. They follow that device’s volume and mute, bypass the route mute and EQ, and stay out of Audio Matrix’s A2 stream and EQ analyzer. A recorder capturing the physical device can still hear them. The rings show preview levels during playback. Changing tabs, routes or devices stops playback. A2 retains spatial processing and live meters with tests disabled.

### Installation and checks

Keep `10-channels.conf` under `~/.config/pipewire/pipewire.conf.d/` and `MIT_KEMAR_normal_pinna.sofa` under `/usr/share/libmysofa/`. Without this file, a saved headphone route keeps its preference and bypasses spatial processing until the data is available or Speakers is selected. Install the panel, restore executable and plugin together. They use `matrix-eq-v6` in the user runtime directory. Restart `audio-matrix.service` to reload the plugin and `audio-matrix-defaults.service` to load the updated port matching if that helper is running.

Run the isolated checks with Qt Test installed. The LV2 check also requires the voice target.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## Discord screen audio through A2

In Discord's Linux desktop client, choose **system audio** when sharing.
This shares **the full A2 mix**. Check your A2 sends first. Keep Chat muted
on A2 to exclude other callers. Discord's voice input keeps its own route.

The AppImage installs the silent stereo player `audio-matrix-discord.service`
and a WirePlumber rule on first launch or `--install-services`. Leave the
`A2-Stream` player on A2. Discord opens a monitor for each playback stream.
WirePlumber sends A2 only to the monitor of the continuous silent player
(`matrix_discord_clock`), so pausing or closing another app cannot interrupt
that feed. If the player disappears or an app-only share skips it, the rule
leaves the capture disconnected. It never substitutes another app or the mic.

The helper embeds all three files. Installation adopts the known standalone
setup. It leaves custom files without the management header, symlinks and
masked units alone. The files use the user's XDG directories, normally
`~/.config/systemd/user/audio-matrix-discord.service`,
`~/.config/wireplumber/wireplumber.conf.d/90-discord-a2.conf` and
`~/.local/share/wireplumber/scripts/discord-a2.lua`.

To opt out, rename the WirePlumber configuration to `90-discord-a2.conf.disabled`
in the same directory, run `systemctl --user disable --now audio-matrix-discord.service`
and restart WirePlumber when it is safe to interrupt audio. Both setup and
recovery respect the disabled file. To opt back in, remove the disabled
file and run `--install-services` again.

## Audio Recovery

For a source installation at `~/.local/share/audio-matrix`, build `audio-matrix-helper` in `build` and enable the independent watchdog from the project directory.

```sh
systemctl --user enable --now "$PWD/routing/audio-matrix-recovery.service"
journalctl --user -u audio-matrix-recovery.service -f
```

In **Settings → Audio Recovery**, **Automatic Discord recovery** checks
the managed A2 files, service, player process and stereo links every 20 seconds.
The watchdog can restore the A2 sink, replace missing or outdated managed files,
enable a disabled player and start a stopped one. An active player with broken
links gets a second check before a targeted restart. The watchdog retries
failed player repairs after two minutes. **Recover audio services** also
runs A2 repair when automatic recovery is off.

A changed WirePlumber rule can require a brief audio interruption. Automatic
activation waits until Discord releases voice and screen capture. If full
restarts are disabled, the **WirePlumber reload pending** status remains
until WirePlumber restarts, for example at the next login. The player alone
never triggers a full audio restart. Restart the share if Discord lost its
monitor during a repair.

New Discord renderer crashes, Discord core dumps for this user and manual
requests also trigger broader audio checks with a shared two-minute cooldown.
A manual request restarts the sharing portals. Full recovery can interrupt
all audio. **Healthy** reports local routes and services. It cannot verify
Discord's encoder, remote sound or future compatibility.

Microphone switching waits for the live route to settle before saving. If that
fails, the panel offers to reload just the Audio Matrix filters and retry.
The route helper skips automatic microphone repair during a switch.

With `BUILD_TESTING=ON`, run `ctest --test-dir build -R 'discord_|routing_controls' --output-on-failure` for isolated installation, recovery, microphone and PipeWire capture tests.
