# Building and maintaining Audio Matrix

[Project overview](../README.md) · [User guide](guide.md) · [Source layout](#source-layout)

## Build the panel

Use CMake with a C++17 compiler, Qt 6 Widgets and Network, libmysofa, libpipewire-0.3 and libpulse development files. The build uses FFmpeg and the `Front_Center.wav` reference from alsa-utils for the listening scene.

Install the KDE Frameworks 6 GlobalAccel development package to enable KDE global shortcuts.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target panel
```

The optional HDR build uses C++20, Qt 6.10 or later with matching private GUI headers, KF6Screen, Wayland client libraries, wayland-scanner and the color management, single pixel buffer and viewporter protocols. Rebuild after upgrading Qt because the native Wayland window interface uses private headers. Configure with `-DMATRIX_HDR=OFF` to omit this integration.

## Tests

Run the isolated checks with Qt Test installed. The LV2 check also requires the voice target.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

With `BUILD_TESTING=ON`, run `ctest --test-dir build -R patchbay_integration --output-on-failure` to exercise routing on a private PipeWire server. The test uses simulated sources and sinks, checks the actual audio samples after downmixing, and exercises video when GStreamer and the PipeWire plugin are available.

With `BUILD_TESTING=ON`, run `ctest --test-dir build -R 'discord_|routing_controls' --output-on-failure` for isolated installation, recovery, microphone and PipeWire capture tests.

## Build an AppImage

To package a release, install the panel build dependencies, LV2, RNNoise and OpenSSL development files, libmysofa's KEMAR data, Qt 6's `qmake6`, platform plugins and OpenSSL backend, `rsvg-convert`, [linuxdeploy](https://github.com/linuxdeploy/linuxdeploy/releases) and [appimagetool](https://github.com/AppImage/appimagetool/releases). Use a build system with the oldest glibc and CPU baseline you intend to support. Install Qt Wayland development files and plugins on the build system to include native Wayland support.

```sh
LINUXDEPLOY=/path/to/linuxdeploy APPIMAGETOOL=/path/to/appimagetool tools/build_appimage.sh
```

The script writes to `build/release` by default and records the build host's glibc version and any required x86 ISA level in the filename. Set `APPIMAGE_RUNTIME` to a local [Type 2 runtime](https://github.com/AppImage/type2-runtime/releases) to package without a network lookup. Set `AUDIO_MATRIX_VERSION` to override the Git-derived version.

The AppImage uses the host's `libpipewire-0.3.so.0` so the routing helper can find the matching PipeWire and SPA modules across distributions. The build fails if the library ends up in the bundle.

## Source installations

For a source installation, run `build/panel` directly. CMake builds `build/audio-matrix-helper` alongside it and links the writable `matrix.conf` into the build directory. After rebuilding, close any open mixer and launch it again. Launching the panel while it is running brings the existing instance forward.

The source installation's user service runs the root `panel --restore`. To update that separate binary, stage a copy in this directory and rename it over the installed binary.

```sh
install -m 755 build/panel .panel-next
mv -T .panel-next panel
```

The `voice` build target requires LV2 and RNNoise development files and produces `build/voice.so`. PipeWire loads the installed plugin from `lv2/voice.lv2/`.

For a source installation with a custom defaults service, set its `ExecStart` to the absolute path of `build/audio-matrix-helper` followed by `defaults`. Run `systemctl --user daemon-reload` after editing the unit.

To create a starter routing configuration in a staging directory, run `build/audio-matrix-helper make-config matrix.conf /path/to/staging/matrix.conf`.

### Updating and testing the filters

Build both targets with `cmake --build build`. Install the matching panel, voice.so and LV2 manifest together with matrix.conf. Restart audio-matrix.service after updating the plugin and reopen the panel. The playback plugin follows the active processing rate. Voice Mic stays at 48 kHz. The plugin uses a private session file in XDG_RUNTIME_DIR to exchange settings and short post-EQ sample windows with the panel. The analyzer requests samples only for the visible editor. The Nodes summary independently requests samples for up to three enabled, online sends while it is visible.

The microphone graph maps `playback.volumes` to `mic:volume` so the plugin receives the fader gain directly. The AppImage helper adds this mapping to the runtime graph for older installations without rewriting their saved configuration.

Output names and icons use the PulseAudio endpoint name in LocalAudio/Display settings. Changing a hardware profile may create a new endpoint.

Run the DSP check in a separate runtime directory to avoid touching live settings.

```sh
g++ -std=c++17 -O2 tests/processing.cpp -o build/processing -lrnnoise -pthread -ldl
XDG_RUNTIME_DIR="$(mktemp -d)" build/processing "$PWD/lv2/voice.lv2/"
```

### Installation and checks

Keep `10-channels.conf` under `~/.config/pipewire/pipewire.conf.d/` and `MIT_KEMAR_normal_pinna.sofa` under `/usr/share/libmysofa/`. Without this file, a saved headphone route keeps its preference and bypasses spatial processing until the data is available or Speakers is selected. Install the panel, restore executable and plugin together. They use `matrix-eq-v6` in the user runtime directory. Restart `audio-matrix.service` to reload the plugin and `audio-matrix-defaults.service` to load the updated port matching if that helper is running.

### Recovery service

For a source installation at `~/.local/share/audio-matrix`, build `audio-matrix-helper` in `build` and enable the independent watchdog from the project directory.

```sh
systemctl --user enable --now "$PWD/routing/audio-matrix-recovery.service"
journalctl --user -u audio-matrix-recovery.service -f
```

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

When a user switches A0 or A1, the panel calls the output switcher. The switcher updates `matrix.conf`, moves the corresponding live streams, and verifies the result. If the change fails, it restores the config and reloads the service. EQ, preamp, route mutes, and Voice Mic settings live in the existing `~/.config/LocalAudio/Mixer.ini`. Both the GUI and `panel --restore` use the same filter settings code.
