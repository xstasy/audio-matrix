<p align="center">
  <img src="tools/appimage/audio-matrix.svg" width="80" alt="">
</p>
<h1 align="center">Audio Matrix</h1>
<p align="center"><strong>A Linux mixer and routing graph for PipeWire</strong></p>
<p align="center">
  <a href="https://github.com/xstasy/audio-matrix/releases/latest">Download</a> ·
  <a href="docs/guide.md">User guide</a> ·
  <a href="CHANGELOG.md">Changelog</a> ·
  <a href="docs/development.md">Build from source</a>
</p>

Send game audio and voice chat to your headset, play music through your speakers, and choose exactly what your stream hears. Audio Matrix gives each app a place in the mix and remembers its connections between sessions.

![Audio Matrix with live stereo meters for Mic, Game, Chat, Media, Aux and all three outputs](docs/screenshots/mixer.png)

## Install

Download one AppImage from the [latest release](https://github.com/xstasy/audio-matrix/releases/latest), make it executable in your file manager, and double-click it. The first launch adds **Audio Matrix** to your applications menu and starts the audio services for your user account. Open a newer AppImage the same way to upgrade and keep your settings.

| Build | System requirements |
| --- | --- |
| **Linux x86-64** | General-purpose build for x86-64 systems with glibc 2.39 or newer |
| **CachyOS x86-64-v4** | x86-64-v4 CPU and glibc 2.44 or newer. Includes KDE global shortcuts and HDR meters |

Both builds use PipeWire, WirePlumber, the PipeWire PulseAudio server, systemd user services, and the PipeWire and PulseAudio command-line tools. Discord system audio routing requires WirePlumber 0.5 or newer. See the [release notes](https://github.com/xstasy/audio-matrix/releases/latest) for Ubuntu 24.04 compatibility and checksums.

## Set up your first mix

1. **Choose where you listen.** Click **A0** to select your main device and **A1** for a second output.
2. **Group your apps.** Click **Game**, **Chat**, **Media** or **Aux** to assign a running app. Each group has its own fader and mute.
3. **Build your stream.** Use the three switches under each fader to send that group to A0, A1 and **A2 Stream** independently. Leave Chat off A2 to keep callers out of the stream.
4. **Set up your voice.** Choose your input under **Mic**, then select **Voice Mic** in your chat or recording app.

> [!IMPORTANT]
> Discord’s **system audio** option shares the full A2 mix. Check the A2 switches before sharing your screen.

## Follow the signal in Nodes

Drag a cable to add or move a connection. Select a bus to trace its destinations, or pin it to keep its meters visible while editing another route.

![The Game route highlighted from Arena to a headset, speakers and A2 Stream. Chat and music stay out of the recording.](docs/screenshots/nodes.png)

In this mix, the stream recorder receives Game and Media. The headset and speakers also receive Chat and Aux. The microphone has a separate path to voice chat.

## Shape each output

| Playback | Voice Mic |
| --- | --- |
| [![Game EQ, virtual 7.1 speakers and live spectrum](docs/screenshots/spatial.png)](docs/screenshots/spatial.png) | [![Walkie Talkie microphone EQ with noise suppression, gate, compressor and limiter](docs/screenshots/mic.png)](docs/screenshots/mic.png) |
| Tune each send with its own EQ, preamp and spatial settings. Preview virtual 7.1 speakers on your listening device. | Save a voice preset and adjust noise suppression, gate, compression and limiting. RNNoise is included. DeepFilterNet downloads on demand. |

**Auto** follows playback sample rates. Choose a fixed rate from the A0 or A1 menu to request a specific clock. For direct stereo listening, [bit-perfect playback](docs/guide.md#output-format) reserves one output and checks the signal path before unmuting. Lower your hardware volume first because direct playback bypasses software gain and effects.

## Development

Audio Matrix uses C++ and Qt 6. The [development guide](docs/development.md) covers dependencies, CMake builds, tests and AppImage packaging.

[Report a bug](https://github.com/xstasy/audio-matrix/issues/new) with the Audio Matrix version, distribution, PipeWire and WirePlumber versions, and steps to reproduce it.
