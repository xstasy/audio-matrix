# Audio Matrix

Audio Matrix mixes the Game, Chat, Media, and Aux buses into two selectable physical outputs and an A2 stream output. The Qt panel also controls the Voice Mic filter.

## Source layout

| Path | Responsibility |
| --- | --- |
| `src/panel/main.cpp` | Panel startup, single-instance window, and the service's `--restore` entry point |
| `src/panel/mixer_widget.cpp` and `filter_pages.cpp` | Mixer, EQ, and Voice Mic controls and display |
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

The build writes `build/panel`. The desktop launcher and user service run the root `panel` binary. When ready to install a rebuilt panel, stage a copy in this directory and rename it over the installed binary.

```sh
install -m 755 build/panel .panel-next
mv -T .panel-next panel
```

The optional `voice` build target requires LV2 and RNNoise development files and produces `build/voice.so`. PipeWire loads the installed plugin from `lv2/voice.lv2/`.

The root Python entry points `outputs.py` and `route-defaults.py` link to their source in `routing/`. The root `matrix.conf` is the live routing graph and includes all four A2 Stream routes. The generator accepts an output directory for the old two-output graph. Use a staging directory because that graph omits A2.
