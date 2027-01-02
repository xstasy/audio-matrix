<p align="center">
  <img src="tools/appimage/audio-matrix.svg" width="80" alt="">
</p>
<h1 align="center">Audio Matrix</h1>
<p align="center"><strong>A Linux mixer and routing graph for PipeWire</strong></p>
<p align="center">
  <a href="https://github.com/xstasy/audio-matrix/releases/latest">Download</a> ·
  <a href="docs/guide.md">User guide</a> ·
  <a href="docs/headsets.md">Headset support</a> ·
  <a href="CHANGELOG.md">Changelog</a> ·
  <a href="docs/development.md">Build from source</a>
</p>

Send game audio and voice chat to your headset, play music through your speakers, and choose exactly what your stream hears. Audio Matrix gives each app a place in the mix and remembers its connections between sessions.

![Audio Matrix with 59% battery beside the headphone icon in the top bar. The Chat and A0 meters are active, and Chat is excluded from the stream.](docs/screenshots/mixer-v0.4.0.png)

## Install

Download one AppImage from the [latest release](https://github.com/xstasy/audio-matrix/releases/latest), make it executable in your file manager, and double-click it. The first launch adds **Audio Matrix** to your applications menu and starts the audio services for your user account. Open a newer AppImage the same way to upgrade and keep your settings.

| Build | System requirements |
| --- | --- |
| **Linux x86-64** | General-purpose build for x86-64 systems with glibc 2.39 or newer |
| **CachyOS x86-64-v4** | x86-64-v4 CPU and glibc 2.44 or newer. Includes HDR meters |

Both builds use PipeWire, WirePlumber, the PipeWire PulseAudio server, systemd user services, and the PipeWire and PulseAudio command-line tools. Fluxer and Discord screen audio routing requires WirePlumber 0.5 or newer. See the [release notes](https://github.com/xstasy/audio-matrix/releases/latest) for Ubuntu 24.04 compatibility and checksums.

## New in v0.9.2

Run [EasyEffects after Mic processing](docs/guide.md#easyeffects-before-voice-mic) and keep **Voice Mic** selected in your apps. When EasyEffects closes, Voice Mic switches to the processed mic directly. Your effects return automatically when the chain is ready.

Move one **Fluxer audio** cable in **Nodes** to save a channel for watched streams and notifications. All regular players from that client return to it after a restart. [Individually managed callers](docs/participants.md#join-a-call) stay on **Chat**.

On an official v0.8.0 or newer AppImage, open **Settings** and select **Check for updates**. See [signed updates](docs/guide.md#updates) and the [full changelog](CHANGELOG.md).

## Visualizer

Explore 206 live visuals and 1,602 named presets. Visualizer starts on Aux. Right-click the picture and add Media to drive a single visual with both channels. The mix you hear stays the same.

Star favorites and drag them into order. Turn on **Shuffle favorites** to crossfade between them. Adjust the interval and fade time in [Visualizer settings](docs/visual-settings.md).

Drive other apps with [live music analysis](docs/visual-socket.md) from Aux, Media or both. Subscribe to beats, stereo spectra, guitar and singing cues even while Audio Matrix is in the tray. Sharing audio samples is off by default.

**Now playing** can show the tracks on both channels in opposite corners. In [Visualizer settings](docs/visual-settings.md), choose a cover style or adjust spectrum fidelity from 64 to 4,096 bands per channel.

Double-click for fullscreen or detach the picture to keep it running while you mix. With **Settings → Meter performance** set to **High**, Visualizer follows the refresh rate of its own display by default. Enable **Display override** to use the same rate on every screen (30–1,000 Hz). You can also turn on [stereo spectrum analyzers](docs/guide.md#mixer-meters-themes-and-hdr-indicators) beside the Mixer faders.

## Mixer and routing

Both AppImages support [global shortcuts on KDE Plasma](docs/controllers.md#keyboard-and-desktop). With another app focused, tap **F22** to select a channel. **F23** lowers its volume by 1 dB and **F24** raises it by 1 dB. Hold **F22** for half a second to toggle Voice Mic mute. Your existing Plasma assignments carry over.

- Move an app between channels in [Nodes](docs/guide.md#nodes). Audio Matrix restores missing playback ports on an idle destination.
- With a compatible Fluxer client, use [Fluxer voices](docs/participants.md) to adjust each caller’s volume, mute and effects before Chat.
- Hover over the [headset battery icons](docs/headsets.md) to see exact percentages. Supported Arctis base stations show the headset first and the spare second. GameBuds show left and right.
- Maxwell shows a lightning bolt when charging over a detected USB-C data connection to this computer.
- Use the headset switch to mute Voice Mic. **Releasing the switch unmutes Voice Mic**, even after a software mute. The tray icon shows your mic status.
- If you speak while software-muted, the Mic strip pulses in the theme’s mute color while an app is using Voice Mic, including through EasyEffects.
- Choose icons for A0, A1 and A2 in **Settings → Channels and outputs**. A0 and A1 icons follow the device when you swap outputs.
- [Automatic Maxwell recovery](docs/headsets.md#maxwell-dongle-recovery) waits for calls, recordings and screen shares to end before resetting an unresponsive receiver.

For a wider stereo mix, open a playback channel, choose an output and turn on **[Spatial audio](docs/guide.md#spatial-audio) → Full stereo upmix**. Drag the virtual speakers on the map to place them. Native surround takes priority when available.

Create up to 32 [playback channels](docs/guide.md#channels-and-outputs), disable unused outputs and [route apps automatically](docs/guide.md#playback-rules). Open [Meters](docs/guide.md#meters-and-output-delay) beside Settings to check loudness or align outputs. Right-click a mixer control to assign a [global shortcut or MIDI control](docs/controllers.md). The release includes a separate download for OpenDeck and StreamController.

**Upgrading from an earlier build?** Finish calls, recordings and screen shares first. If you use the background controller, choose **Settings → Quit Audio Matrix** before opening the new AppImage. Source installations should [upgrade the panel, graph service and plugin together](docs/development.md#upgrades-and-rollback).

## Set up your first mix

1. **Choose where you listen.** Click **A0** to select your main device and **A1** for a second output.
2. **Group your apps.** Click **Game**, **Chat**, **Media** or **Aux** to assign a running app. Each group has its own fader and mute.
3. **Build your stream.** Use the output switches under each fader to send that group to A0, A1 and **A2 Stream** independently. Leave Chat off A2 to keep callers out of the stream.
4. **Set up your voice.** Choose your input under **Mic**, then select **Voice Mic** in your chat or recording app.

> [!IMPORTANT]
> With the WirePlumber policy active and A2 enabled, [Fluxer screen audio](docs/guide.md#fluxer-screen-audio-through-a2) and Discord’s **system audio** share the full A2 mix. Fluxer’s individual app selections do not limit that mix. Muting A2 silences the stream. Disabling A2 restores ordinary capture, which can expose other apps immediately on a live Fluxer share.

## Follow the signal in Nodes

Drag a cable to add or move a connection. Select a bus to trace its destinations, or pin it to keep its meters visible while editing another route.

![Nodes highlights the three Game sends. Spotify feeds Aux, Discord Voice feeds Chat, and Voice Mic passes through EasyEffects to Discord.](docs/screenshots/nodes.png)

In this mix, Spotify reaches both the headset and A2 through **Aux**. Discord Voice goes only to the headset through **Chat**. To keep music out of the stream, turn off **A2** on Aux.

## Shape each output

### Playback

Each send has its own EQ, preamp and spatial settings. Here, **Aux** uses a custom EQ and virtual 7.1 speakers for the **A0** headphones. You can adjust what you hear without changing the music on A2.

![Aux on A0 with the virtual speaker positions, live spectrum and ten EQ bands](docs/screenshots/spatial.png)

**Auto** follows playback sample rates. Choose a fixed rate from the A0 or A1 menu to request a specific clock. For direct stereo listening, [bit-perfect playback](docs/guide.md#output-format) reserves one output and checks the signal path before unmuting. Lower your hardware volume first because direct playback bypasses software gain and effects.

### Voice Mic

Open **Mixer** and speak into your unmuted mic. The **Mic** strip shows the processed level even when no app is recording. Switching tabs, minimizing the window or closing it to the tray stops the Mixer’s mic capture.

Start with the **Recommended** preset or save your own. Use [**Voice gate**](docs/guide.md#eq-presets-and-microphone-processing) on the **Mic** tab to quiet breathing when you aren't speaking. It works independently of noise suppression, the noise gate, compression and limiting. RNNoise is included. DeepFilterNet downloads on demand.

![Mic tab showing the Recommended EQ preset, strong DeepFilterNet noise suppression, an active noise gate and compressor, and the limiter turned off](docs/screenshots/mic.png)

## Development

Audio Matrix uses C++ and Qt 6. The [development guide](docs/development.md) covers dependencies, CMake builds, tests and AppImage packaging.

[Report a bug](https://github.com/xstasy/audio-matrix/issues/new) with the Audio Matrix version, distribution, PipeWire and WirePlumber versions, and steps to reproduce it.
