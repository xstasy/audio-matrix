# Building and maintaining Audio Matrix

[Project overview](../README.md) · [User guide](guide.md) · [Controls](controllers.md) · [Source layout](#source-layout)

Follow the [project commit rules](../AGENTS.md#git-commits) when contributing changes.

## Build the panel

Build the panel, native helper and audio plugin from the same checkout. The graph service loads the LADSPA descriptors in `voice.so`. The same library also provides the LV2 playback and voice processors.

| Component | Dependencies |
| --- | --- |
| Build tools | CMake 3.16 or newer, a C++17 compiler, pkg-config, FFmpeg and the `Front_Center.wav` reference from alsa-utils |
| Panel and controls | Qt 6.4 or later with Widgets, Network, D-Bus, Concurrent, Quick Widgets, Shader Tools and `qsb`, OpenSSL 3 development files, Vulkan headers, ALSA, GIO and xkbcommon development files |
| Audio and metering | Development files for libpipewire-0.3, libpulse, libmysofa, libebur128, SpeexDSP (`speexdsp`) and single-precision FFTW (`fftw3f`) |
| Graph and DSP | LV2, RNNoise, Lilv (`lilv-0`) and X11 development files. The [per-caller effects host](participant-effects.md) uses X11 for native LV2 editors. These editors need XWayland on Wayland |
| Desktop integration | Global shortcuts on Plasma use its running KGlobalAccel D-Bus service. No KDE development package is required for shortcuts. See [desktop and controller support](controllers.md) for other hosts |
| Headphone spatial processing | `/usr/share/libmysofa/MIT_KEMAR_normal_pinna.sofa` or the file named by `AUDIO_MATRIX_SOFA`. A missing file leaves the saved preference intact and bypasses the headphone processing |

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target panel voice
```

The optional HDR build uses C++20, Qt 6.10 or later with matching private GUI headers, KF6Screen, Wayland client libraries, wayland-scanner and the color management, single pixel buffer and viewporter protocols. Rebuild after upgrading Qt because the native Wayland window interface uses private headers. Configure with `-DMATRIX_HDR=OFF` to omit this integration.

## Tests

Install Qt Test. The private audio tests need a host that permits local Unix sockets, PipeWire and its PulseAudio server, WirePlumber, the PipeWire and PulseAudio command-line tools, Bash and Python 3. Install Node.js and Python 3 to include both Stream Deck host simulations. GStreamer and its PipeWire plugin enable the video case.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

To exercise just the graph, routing and capture paths, run

```sh
ctest --test-dir build --output-on-failure \
  -R '^(live_graph|mic_insert|panel_background|meter_integration|mixer_spectrum_integration|muted_speech|headset_mic|stream_effect|patchbay_integration|routing_rules|routing_controls|playback_formats|discord_a2|fluxer_a2|discord_recovery)$'
```

| Test | What it checks |
| --- | --- |
| `headset`, `arctis`, `maxwell_activity` | Check protocol fixtures, switch changes, battery labels, tray timing, recovery limits and call, recording and share detection |
| `headset_mic`, `muted_speech` | Run the background controller with simulated switch reports and verify speech detection, silent recording and consumer tracking on direct and EasyEffects-style paths on a private PipeWire server |
| `mic_insert` | Records Voice Mic through a simulated EasyEffects Output level filter with Easy Effects Source absent or muted. Checks partial and mixed paths, gain, limiter, mute, link repair and switching gaps. Restarts the graph and simulated Fluxer players, including a single player, a notification and a separate caller. |
| `plasma_shortcuts` | Starts the panel on a private D-Bus and virtual KWin session. Checks F22–F24 registration, Plasma reassignment, restoration on startup and release on exit |
| `live_graph` | Runs the real plugin on a private PipeWire session. It simulates reused port IDs during startup and checks all eight Aux send channels. It counts gaps and repeats in synthetic playback and Voice Mic during edits and a failed transaction, checks channel replacement and disabled outputs, and verifies that private audio stays out of A2 until an explicit move |
| `panel_background` | Checks a real background controller with a simulated browser, title change, private normalized playback and a targeted fader action. Verifies a clean exit when Settings stays open past the `--action settings` socket timeout |
| `visual_*` | Check [live audio](visual-audio.md), [scene resources](visual-engine.md), settings, window transitions, pinning and source selection. The GPU and window tests need a graphical desktop and use synthetic inputs. |
| `mpris`, `visual_players`, `visual_players_integration`, `visual_art` | Exercise two simulated players on a private D-Bus with `dbus-run-session`, playback matching, isolated PipeWire routes and thumbnail loading. |
| `meters`, `meter_integration` | Check loudness, true peaks, correlation, rolling history, and native multi-channel pre- and post-fader monitoring |
| `mixer_spectrum`, `mixer_spectrum_integration` | Check stereo separation, mono, resolution, silence and decay. Feed surround signals to the Mixer's passive stereo monitors and verify fader gain, mute and device changes |
| `channel_strip`, `crossfader` | Check peak and spectrum rendering, gain controls, saved preferences and analysis on visible channels across layout changes and paging |
| `meter_performance` | Check the five shared refresh targets, display changes and overrides, Mixer bass detail, legacy fixed rates and live Settings descriptions |
| `stream_effect` | Measures independent per-stream volume and normalization paths and checks that another application cannot use a private processing sink |
| `patchbay_integration`, `routing_rules` | Exercise saved and live connections, downmixing, rate selection, strict playback and read-only processing links |
| `discord_a2`, `fluxer_a2`, `discord_recovery`, `routing_controls` | Check capture, opt-out, installation, recovery and microphone handling with private audio or simulated services |

Review skipped tests as well as failures. Some shell fixtures return 77 when prerequisites are missing. A build without the `voice` target omits `live_graph`, `panel_background`, `stream_effect`, `voice` and `spatial_lv2`. Hardware feedback, desktop shortcuts, real Discord and wireless-device timing need separate checks on the intended system.

The shared meter clock uses the preset or legacy fixed rate unless `LocalAudio/Display` has a valid `displayOverrideHz` (30–1,000 Hz). That value takes priority over every preset’s rate. The preset still determines Mixer spectrum detail. Qt 6.8 and newer accept nanosecond timer intervals. Older builds round to whole milliseconds. Only visible Mixer spectra run FFTs on fresh 48 kHz audio. Low and Medium use 4,096 samples (85 ms, 11.72 Hz spacing). High through Ultra add an 8,192-sample bass window (171 ms, 5.86 Hz spacing) and blend the results from 150 to 250 Hz. Numeric readings keep a separate 125 ms interval.

Mixer and Nodes use the fast channel monitors while visible. The EQ editors keep their display clock without opening all channel monitors. Hiding the window or switching to Visualizer stops that clock. When the desktop reports that the window is no longer exposed, Mixer clears its spectrum history and stops collecting samples for it. A detached visualizer or socket subscriber can keep using the same monitor. Pinned meters also keep running independently.

### v0.8.0 verification

The general build passed 45 selected tests and 13 additional microphone cases on Ubuntu 24.04.5 with Qt 6.4.2. The isolated builder had no live audio server. The update transfer test used two disposable AppImages, a temporary signing key and a loopback server. It exercised interrupted transfers, rollback after a failed launch and successful replacement. A separate transfer reconstructed the public v0.7.2 native AppImage from a v0.7.1 seed using GitHub Releases.

See the [release notes](https://github.com/xstasy/audio-matrix/releases/tag/v0.8.0) for the final native and package checks. To authenticate either download, follow the [signature verification instructions](updates.md#verify-a-release-manually). Both package builds use the public key. Signing happens separately after verification.

### v0.7.2 verification

The native Release build passed all 63 tests. The general build passed 42 selected tests and 13 additional microphone cases on Ubuntu 24.04.5 with Qt 6.4.2. The packaged controller also started and quit offscreen there. The Ubuntu builder had no live audio server. See the [release constraints](#release-constraints).

Both AppImages passed startup, shutdown and eight integration checks each on the native host. The package test harness initially looked for the channel configuration in the wrong directory. Both background checks passed after correcting the harness path. Private graph edits produced zero discontinuities in synthetic playback and Voice Mic.

Synthetic speech moved the Mixer meter with no other recorder. Tests checked that mute and visibility changes release the Mixer’s capture, the Visualizer shares it, and the meter does not count as a call. Reconnect fixtures covered an existing WirePlumber link, a Pulse move, a direct repair and delayed device startup. They measure link confirmation from the observed audio port. Physical headset startup time was not measured for this release.

### v0.7.1 verification

The native Release build passed 62 of 63 tests on the first run. The Visualizer shuffle check timed out waiting for a transition after a dialog closed. It passed twice in a row on a private KWin desktop. The general build passed 42 selected tests and 12 additional microphone cases on Ubuntu 24.04.5 with Qt 6.4.2. The packaged controller also started and quit offscreen there. The Ubuntu builder had no live audio server. See the [release constraints](#release-constraints).

On the native host, both AppImages passed startup and shutdown checks and eight integration tests each. The private graph test restored the mic with another input available, preserved mute across reconnects and restored a lost Voice Mic link to a running recorder. Layout changes produced zero discontinuities in the synthetic playback and microphone recordings.

Simulated devices covered Bluetooth ports, delayed startup beyond four checks and unplugging during retries. A physical Maxwell power cycle confirmed that capture resumed and the Fluxer recording stream stayed open. WirePlumber owned the resulting link. The hardware check could not distinguish automatic reconnection from a request by Audio Matrix.

### v0.7.0 verification

The native Release build passed all 63 tests. The general build passed 42 selected tests on Ubuntu 24.04.5 with Qt 6.4.2, including the local visual socket, Voice gate and routing tests. The Ubuntu builder had no live audio server. See the [release constraints](#release-constraints) for WirePlumber compatibility.

Both AppImages started in the background, opened the analyzer socket and quit cleanly on the native host. Each passed eight private integration checks covering live routing, participant audio, spatial processing, background control, headset mute, muted speech, Visualizer mic input and Plasma shortcuts. The routing test verified all eight Aux channels after port IDs changed and measured zero playback or Voice Mic discontinuities during graph edits. These checks did not exercise 24 hours of continuous playback.

### v0.6.0 verification

The native Release build passed all 62 tests, including Fluxer A2 capture, caller effects and routing, Nodes, meter performance, gamepad navigation and Visualizer timing. The general build passed 41 selected tests on Ubuntu 24.04.5 with Qt 6.4.2. Its packaged controller also started and exited offscreen there.

Both AppImages passed nine integration checks each on the native host using private audio and desktop sessions. The checks covered the participant service with the Fluxer writer, paused playback, spatial processing, live routing, the background controller, headset mute, muted speech, the Visualizer mic input and Plasma shortcuts. The live routing checks measured zero discontinuities in playback and Voice Mic. The Ubuntu build environment had no running audio server. See the [release constraints](#release-constraints) for WirePlumber compatibility.

### v0.5.1 verification

The native Release build passed all 55 tests. The general build passed 37 selected tests and an offscreen controller startup check on Ubuntu 24.04.5 with Qt 6.4.2. Both AppImages passed the private audio and controller checks on the native host, with zero playback or Voice Mic discontinuities during routing changes.

The shuffle tests covered favorite selection, saved timings, pausing in a hidden tab, manual selection and moving between windows during a fade. The native Vulkan renderer and the general build’s OpenGL renderer both passed the [crossfade checks](visual-engine.md#shuffle-transitions) and rendered all 206 visuals and 1,602 named presets without blank frames. The general build used a virtual Wayland desktop for these checks. Native fullscreen tests confirmed 3840 × 2160 framebuffers at display targets of 165 Hz and 239.99 Hz.

### v0.5.0 verification

The native Release build passed all 55 tests. The stream effect routing test timed out in one parallel run and passed three consecutive runs in isolation. On two 4K monitors at 110% desktop scale, the fullscreen menu and Vulkan framebuffer both reported 3840 × 2160. The display targets were 239.99 Hz and 165 Hz.

The general build passed 37 selected tests and an offscreen controller startup check on Ubuntu 24.04.5 with Qt 6.4.2. On the native host, a virtual Wayland session exercised tab setup, detaching, fullscreen and returning to the tab with the general package’s Qt libraries. The GPU sweep rendered all 206 visuals and 1,602 named presets without blank frames on both the native Vulkan build and the general build’s OpenGL path.

Both AppImages passed the private routing, spatial LV2, background control, simulated headset, muted speech, Visualizer microphone and Plasma shortcut checks. The isolated graph tests measured zero playback and Voice Mic discontinuities during layout changes. The Ubuntu builder did not run a live PipeWire server.

### v0.4.3 verification

The native Release build passed all 31 tests. The general build passed 19 selected tests on Ubuntu 24.04.5 with Qt 6.4.2. Its background controller started and exited offscreen. The Ubuntu test environment lacked a PipeWire server, so the live audio tests below ran on the native host.

Both AppImages passed the same tests in private PipeWire sessions. Moving a paused player onto Aux left all eight links in `init`. Each build accepted the route without a warning, and all eight links became active on resume. The startup test removed playback and monitor ports from new channels and verified recovery. The layout tests measured zero playback and Voice Mic discontinuities, and the simulated private call stayed off A2.

Both packages passed the spatial LV2, simulated headset switch, muted-speech and private Plasma shortcut checks. The spatial tests use controlled signals to check channel levels and native surround priority. Perceived direction depends on the recording and listening setup.

### v0.4.2 verification

The native Release build passed all 31 tests. The Ubuntu 24.04.5 build passed 19 selected tests with Qt 6.4.2. The general AppImage started and exited cleanly offscreen on Ubuntu.

On the native host, both packaged controllers registered F22–F24 in a private Plasma Wayland session and restored a reassigned shortcut after a controller restart. Simulated key presses selected Game with F22, raised and lowered its volume with F24 and F23, and toggled Voice Mic mute on two successive F22 holds. Neither panel links to KF6GlobalAccel.

Both packages passed the background routing, simulated headset switch and muted-speech checks. The isolated graph tests measured zero playback and Voice Mic discontinuities during layout edits.

### v0.4.1 verification

The native Release build passed all 30 tests. The Ubuntu 24.04.5 build passed 19 selected tests with Qt 6.4.2. The general AppImage started offscreen, created all 31 expected audio nodes on PipeWire 1.0.5 and exited cleanly.

Both packaged helpers moved a simulated Spotify stream from Media to Aux after the test removed the front-right and LFE inputs on Aux. The test verified eight active links to the original Aux bus, matching speaker positions, restored output sends and no extra downmix. A live Spotify move also confirmed eight matching links and the saved Aux route.

Both packages passed the background panel, simulated headset switch and muted-speech checks on the native host. The battery tests used Arctis packet and daemon fixtures and simulated Maxwell USB connections. Verification with a physical Arctis spare and a charging Maxwell is still pending.

### v0.4.0 verification

The native Release build passed all 30 tests. The Ubuntu 24.04.5 build passed 19 selected tests with Qt 6.4.2. Its packaged controller opened and exited offscreen, and the graph service created all 31 expected nodes on PipeWire 1.0.5.

On the native host, both AppImages recovered dropped routes with zero measured discontinuities in playback and Voice Mic during layout edits. The simulated private call stayed off A2. Both packages passed the headset switch and muted-speech checks with direct and EasyEffects-style capture paths. The two native capture tests also passed five consecutive runs each.

A physical Maxwell receiver reported battery and mute status. The recovery checks used simulated USB failures and PipeWire snapshots. Physical Arctis devices and recovery of a stalled physical receiver still need verification. See [headset coverage](headsets.md#usb-protocol-coverage).

### v0.3.2 verification

The native Release build passed all 25 tests. The Ubuntu 24.04 build passed 16 selected tests and the packaged startup check. Both test suites verified that Nodes follows microphone name changes and hides the KWin → plasmashell preview while keeping shared endpoints visible. The preview test uses a simulated graph.

On the native host, both AppImages recovered deliberately dropped playback routes in an isolated session. The playback and Voice Mic recordings had zero discontinuities during layout edits. The simulated private call stayed off A2 in both packages.

### v0.3.1 verification

The native Release build passed all 25 tests. The Ubuntu 24.04 build passed the 16 selected tests and an offscreen startup check with an isolated PipeWire server. Both packaged controllers kept the simulated private call off A2 during a channel change.

The `live_graph` test now removes a Game filter during startup, then drops Media → A1 and a muted Game → A2 send after startup. It checks that both ends of each route return, the muted send stays disconnected and the other PipeWire nodes retain their serial numbers. The `discord_recovery` test delays the Media route until the fifth setup check and verifies that setup leaves the audio services running.

### v0.3.0 verification

The CachyOS x86-64-v4 Release build passed all 25 tests with glibc 2.44, Qt 6.12.1, PipeWire 1.6.12, WirePlumber 0.5.21 and libebur128 1.2.6. The general x86-64 build used Ubuntu 24.04.5, glibc 2.39 and Qt 6.4.2, with the RNNoise library from the checksum-verified v0.2.1 general AppImage. It passed 16 selected tests. In the isolated Ubuntu environment, the packaged controller started and exited offscreen and the graph service created the default buses, Voice Mic and sends on PipeWire 1.0.5.

| Check | Result |
| --- | --- |
| Live graph | Playback and Voice Mic recordings had zero discontinuities across a failed edit, rollback, channel transfer and output changes. |
| Packaged background controller | A simulated browser started with a generic title. The private call measured −23.00 LUFS on Aux and then Chat after removing Aux. The A2 recording contained only silence, including after the title changed to Music. |
| Native meters | The 5.1 and 7.1 tests measured −21.51 LUFS and −20 dBTP on one surround speaker. A 6 dB cut reduced both readings by 6. The rolling history test advances a simulated clock past one hour. |
| Qt interface | An offscreen panel applied a live channel addition, saved a rule, required a replacement on deletion and reopened with A1 off and A2 enabled. |
| Device and desktop integration | Automated coverage uses simulated MIDI, Deck callbacks, GNOME settings and a test portal. Physical controllers, global shortcut behavior on real Plasma and GNOME desktops, Discord desktop sharing and wireless latency still need manual checks. |

Both packaged controllers passed the private playback and stream isolation test on the CachyOS host. The Ubuntu checks did not exercise a full desktop session or stock WirePlumber 0.4 routing. The simulated history test does not measure resource use during an hour of continuous playback.

## Source installations

Use one graph service per desktop session. The source and AppImage installations share user service names and mixer settings. Before switching builds, finish active calls, recordings and screen shares. Save a copy of the current service files, writable `matrix.conf`, `$XDG_CONFIG_HOME/LocalAudio/` and any custom WirePlumber files. The default configuration directory is `~/.config`.

The examples below assume a checkout in `~/.local/share/audio-matrix`, a build in its `build/` subdirectory and the default XDG paths. Adjust all paths together if your checkout is elsewhere.

### Choose the writable configuration

On a **fresh installation**, create a configuration with unassigned outputs and a disconnected microphone. Run from the checkout directory.

```sh
export AUDIO_MATRIX_CONFIG="$PWD/source-state/matrix.conf"
mkdir -p "$PWD/source-state"
if [ ! -e "$AUDIO_MATRIX_CONFIG" ]; then
    build/audio-matrix-helper make-config matrix.conf "$AUDIO_MATRIX_CONFIG"
fi
```

On an **upgrade**, use the existing writable configuration instead. Set `AUDIO_MATRIX_CONFIG` to that file in the panel environment and in all service definitions below. Without the override, the source helper normally follows the `build/matrix.conf` symlink into the checkout. Keep that template separate from an independent installation's device choices.

### Install the graph and saved-route services

Place the following unit in `~/.config/systemd/user/audio-matrix.service`. Replace the previous standalone `pipewire -c …` command when migrating from a source installation. The helper now owns the graph and can add or retire individual filters while other routes continue playing.

```ini
[Unit]
Description=Audio Matrix playback and microphone filters
After=pipewire.service wireplumber.service
Requires=pipewire.service
PartOf=pipewire.service

[Service]
Environment=AUDIO_MATRIX_CONFIG=%h/.local/share/audio-matrix/source-state/matrix.conf
Environment=LADSPA_PATH=%h/.local/share/audio-matrix/build
Environment=AUDIO_MATRIX_DEEP_PATH=%h/.local/share/audio-matrix/lv2/voice.lv2/deep.so
ExecStart=%h/.local/share/audio-matrix/build/audio-matrix-helper graph-service %h/.local/share/audio-matrix/10-channels.conf %h/.local/share/audio-matrix/source-state/matrix.conf
ExecStartPost=/usr/bin/sleep 1
ExecStartPost=%h/.local/share/audio-matrix/build/panel --restore
Restart=on-failure
RestartSec=2

[Install]
WantedBy=pipewire.service
```

Place this second unit in `~/.config/systemd/user/audio-matrix-defaults.service`. It restores saved patchbay connections and runs the format watcher that connects unmuted sends. Keep it running even with the panel closed. Omitting `--saved-only` also enables the legacy application mappings in `src/helpers/defaults.cpp`.

PipeWire can reuse numeric port IDs while publishing the 7.1 buses. The watcher connects each bus monitor to the matching named input on its send. It marks these passive links with `audio.matrix.send` so it can remove a crossed channel on an active send while preserving unmarked manual patches.

```ini
[Unit]
Description=Audio Matrix saved routes
After=audio-matrix.service
PartOf=pipewire.service

[Service]
Environment=AUDIO_MATRIX_CONFIG=%h/.local/share/audio-matrix/source-state/matrix.conf
ExecStart=%h/.local/share/audio-matrix/build/audio-matrix-helper defaults --saved-only
Restart=on-failure
RestartSec=2

[Install]
WantedBy=pipewire.service
```

For a fresh installation, start both units and open the panel from the same shell that exported `AUDIO_MATRIX_CONFIG`.

```sh
systemctl --user daemon-reload
systemctl --user enable --now audio-matrix.service audio-matrix-defaults.service
systemctl --user status audio-matrix.service audio-matrix-defaults.service
build/panel
```

Select the physical output for A0, optionally choose an A1 device, and select the Voice Mic input. Confirm the microphone signal and review A2 sends before sharing.

### Recovery service and WirePlumber policy

The source [recovery unit](../routing/audio-matrix-recovery.service) runs the helper with `recovery --discord-a2`. It installs and maintains the WirePlumber policy and the managed silent Discord player. The policy also handles initial application routing and Fluxer screen audio. Use WirePlumber 0.5 or newer for these features. Installing or updating the policy may restart WirePlumber, so schedule the first installation outside calls and shares.

Policy version 3 selects one A2 monitor for Fluxer’s newest paired `fluxer-direct-capture-<pid>-<index>-stream` input. Its paired internal sink can outlive several shares. The policy uses the committed layout to switch the reader between `bus_stream` and that sink, keeping the call input independent. The graph service announces A2 changes before saving them, so a tentative disable alone must never release native audio. During a handoff, the old reader releases A2 before its replacement connects. Other readers wait silently until selected or switched to native capture. Nodes hides pooled sinks and projects only the app feeds of a sink the selected reader actually monitors. Its route reconciler removes obsolete A2 cables and leaves native app links and saved rules intact.

Run `fluxer_a2` on a private graph to check the first samples, exclusive handoff and resumption, live switches, rollback, mute and recovery. Use `routing_rules` to check stale cables, pooled sinks, effective source display and grouped Fluxer playback with Qt 6.4 or later.

If using the separate writable configuration above, place this override in `~/.config/systemd/user/audio-matrix-recovery.service.d/config.conf` before starting the recovery service.

```ini
[Service]
Environment=AUDIO_MATRIX_CONFIG=%h/.local/share/audio-matrix/source-state/matrix.conf
```

```sh
systemctl --user daemon-reload
systemctl --user enable --now "$PWD/routing/audio-matrix-recovery.service"
journalctl --user -u audio-matrix-recovery.service -n 50 --no-pager
```

The watchdog respects masked or custom files. Check the journal for an unmanaged policy or a pending reload. A2 off stops the managed player and restores ordinary Discord sharing. End an active Discord system-audio share before changing A2. Application matches at stream creation depend on the metadata available at that time. An explicit destination takes priority. Later title changes and volume rules use the resident panel.

### Upgrades and rollback

1. Finish calls, recordings and shares. Exit the resident controller with `build/panel --quit`. Closing the window keeps it running.
2. Preserve the previous build and settings. For an in-place rebuild, stop the affected services before replacing a loaded plugin. Build `panel`, `audio-matrix-helper` and `voice.so` together.
3. Update the unit paths, run `systemctl --user daemon-reload`, then restart the graph and defaults services together. Restart the recovery unit too if installed. Reopen the panel with the same `AUDIO_MATRIX_CONFIG`.
4. Check the service logs and the saved devices, mutes, Voice Mic input and Discord policy. Ordinary channel edits use the live graph and do not need a service restart.

`10-channels.conf` is now a template for the graph service. On successful startup the service renames an identical, separate regular copy in `~/.config/pipewire/pipewire.conf.d/` to `10-channels.conf.disabled`. It leaves symlinks, modified files and existing backups alone. Check those manually for duplicate definitions. Old server-owned sinks can remain until the next login, so an external application may show their old labels for the rest of the session.

To roll back, restore the matching binaries, units and configuration snapshots together. Restore the static PipeWire drop-in only if the old installation used it. Older services assume four playback buses and three outputs. Review the restored A2 sends before the next share. The v7 panel and plugin share `$XDG_RUNTIME_DIR/matrix-eq-v7`. A v6 service cannot apply a live layout edit from a v7 panel.

## Build an AppImage

Include wayland-client 1.20 or later for named monitor modes and the Qt JPEG, GIF and WebP image plugins for album covers. Ubuntu provides the WebP plugin in `qt6-image-formats-plugins`.

Install the full build dependencies above, OpenSSL development files, libmysofa's KEMAR data, Qt 6's `qmake6`, platform plugins and OpenSSL backend, `rsvg-convert`, [linuxdeploy](https://github.com/linuxdeploy/linuxdeploy/releases) and [appimagetool](https://github.com/AppImage/appimagetool/releases). Install Qt Wayland development files and plugins on the build system to include native Wayland support.

```sh
LINUXDEPLOY=/path/to/linuxdeploy APPIMAGETOOL=/path/to/appimagetool tools/build_appimage.sh
```

The script writes to `build/release` by default. Set `APPIMAGE_RUNTIME` to a local Type 2 runtime to package without a network lookup. Set `AUDIO_MATRIX_VERSION` to override the Git-derived version.

### Release constraints

See [AppImage release signing](updates.md) to build the signed update assets for GitHub Releases.

- Build on the oldest glibc and CPU baseline you intend to support. The script records the build host's glibc version and any higher x86 ISA requirement in the filename. Check each artifact on the target distribution.
- The AppImage uses the host's `libpipewire-0.3.so.0`, PipeWire modules and SPA modules. Packaging fails if that library is bundled. The host also supplies systemd user services, WirePlumber, the PipeWire PulseAudio server, `pactl`, `/usr/bin/pacat`, `pw-cli`, `pw-dump`, `pw-link`, `pw-loopback`, `pw-metadata` and `stdbuf`.
- WirePlumber 0.4 lacks the policy format used here. [Earlier Ubuntu 24.04 checks](../CHANGELOG.md#packaging-and-compatibility) also found limitations with default routing, strict playback, filter ports and surround downmixing. Retest those paths before claiming compatibility for a new release.
- The [controller adapters](controllers.md) install into their respective hosts. The optional DeepFilterNet download targets Linux x86-64. RNNoise remains available when DeepFilterNet cannot load.

AppImage startup installs a versioned backend under `$XDG_DATA_HOME/audio-matrix/appimage/releases/` and keeps the writable `matrix.conf` in the parent directory. The default data home is `~/.local/share`. The installer leaves custom or symlinked service files in place. Check for an older source unit if live editing is unavailable.

`--install-services --defer-audio-restart` stages an upgrade while the existing graph, participant and saved-route services continue running. The recovery service can update immediately. If the WirePlumber policy changes, the installer, watchdog and subsequent desktop launches leave its reload pending until WirePlumber restarts or you request manual recovery.

The in-app updater always stages services with that flag, including during rollback. After the old panel acknowledges the new version over the startup socket, the replacement panel runs `audio-matrix-helper restart-updated-audio`. It uses `systemctl --user try-restart` for the running graph and participant units managed by that bundle. It leaves the defaults service alone. The panel reports a restart failure without rolling back a successful installation. Clearing the restart checkbox passes `--defer-audio-restart` to the replacement panel for this update only. The original v0.9.0 startup handshake uses the automatic default.

## Source layout

| Path | Responsibility |
| --- | --- |
| `src/layout.h` | Stable bus identities, DSP slots, layout validation and saved application rules |
| `src/helpers/live_graph.cpp`, `mic_insert.cpp`, `service_graph.cpp` | Filter hosting, automatic EasyEffects mic routing, graph transactions, compatibility with older templates and per-user layout socket |
| `src/helpers/defaults.cpp`, `formats.cpp`, `devices.cpp` | Send connections, rate negotiation, direct playback and verified device moves |
| `src/helpers/nodes.cpp`, `nodes_engine.cpp` | Endpoint discovery, saved links, speaker matching and replacement-channel transfers |
| `src/helpers/setup.cpp`, `recovery.cpp`, `discord_a2.cpp` | AppImage installation, watchdog and managed Discord integration |
| `routing/`, `tools/appimage/` | WirePlumber hooks, player, recovery unit and AppImage service templates |
| `src/panel/main.cpp`, `mixer_widget.cpp`, `layout_editor.cpp` | Resident panel, mixer, service restore and channel editor |
| `src/panel/routing_page.cpp`, `stream_effect.cpp`, `audio_session.cpp` | Application matching, private gain paths and live PulseAudio controls |
| `src/panel/meters.cpp`, `meter_engine.cpp`, `delay_settings.h` | Monitoring, meter history and saved output delay |
| `src/panel/controls.cpp`, `control_*.cpp`, `controllers/` | Shared actions, keyboard, MIDI and Stream Deck integrations |
| `src/panel/nodes_*`, `filter_*`, `spatial_*` | Patchbay, route controls, EQ and spatial audio |
| `src/eq.h`, `src/spatial.h`, `src/voice/` | Shared DSP state, rendering, voice processing, gain and delay |

User settings live under `$XDG_CONFIG_HOME/LocalAudio/`. The graph and panel share `layout.json`, `Nodes.json` and `Mixer.ini`. Output switching moves the active sends, verifies their destinations, and then saves the device selection in `matrix.conf`. A failed switch attempts to move those sends back without restarting the graph.
