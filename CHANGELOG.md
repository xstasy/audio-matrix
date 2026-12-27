# Changelog

## [v0.5.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.5.1) · 2026-12-27

- Added **Shuffle favorites** to [Visualizer](docs/guide.md#visualizer). Star at least two visuals and click the crossed arrows to play each favorite once per round in random order. Shuffle avoids immediate repeats across rounds.
- Both visuals keep moving and responding to audio during a crossfade. In [Visualizer settings](docs/visual-settings.md), set the **Interval** (5 to 3,600 seconds) and **Fade time** (1 to 15 seconds). The defaults are 30 seconds per visual followed by a 5-second fade.

[Compare v0.5.0 with v0.5.1](https://github.com/xstasy/audio-matrix/compare/v0.5.0...v0.5.1)

## [v0.5.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.5.0) · 2026-12-27

- Added **[Visualizer](docs/guide.md#visualizer)** with 206 live visuals across 14 categories and 1,602 named presets. Search the collection, star favorites and drag them into order. Save custom presets and pin the themed browser and settings panels independently.
- Double-click the picture for fullscreen, choose a monitor by pixel resolution and refresh rate or detach it into a separate window. Switching away from a docked visual stops rendering and releases its audio inputs. A visible detached window keeps running.
- Individual frequencies drive motion and color across the collection. Choose 64 to 4,096 bands per channel in **[Spectrum fidelity](docs/visual-settings.md)**. The default is 512.
- **Now playing** shows up to two matching MPRIS players in opposite corners. Choose animated or still album covers and track labels, or hide both players from the toolbar.
- Right-click to combine virtual channels, outputs and processed Voice Mic for [visual analysis](docs/visual-audio.md). Follow the mixer, normalize active sources or set independent visual gains. Save a shared mix and override it for individual visuals. Voice Mic requires explicit selection after each restart.
- Added optional stereo spectrum analyzers to the [Mixer](docs/guide.md#mixer-meters-themes-and-hdr-indicators). Five **Meter performance** settings control refresh targets. On **High**, Visualizer follows its own display. A separate frame-rate override is available in Visualizer.
- Fixed a controller crash when a shortcut opened Settings and the dialog stayed open past the request timeout.

[Compare v0.4.3 with v0.5.0](https://github.com/xstasy/audio-matrix/compare/v0.4.3...v0.5.0)

## [v0.4.3](https://github.com/xstasy/audio-matrix/releases/tag/v0.4.3) · 2026-12-27

- Added **Full stereo upmix** under [Spatial audio](docs/guide.md#spatial-audio). It sends shared sound to the center, low bass to the subwoofer and separate reflections to the sides and rear. Enable it independently for each channel and output. Native surround takes priority.
- Moved speaker positioning and mirroring onto the map. The speaker rings now show quiet signals down to −120 dBFS.
- Fixed a startup race that could leave Chat missing playback ports while EasyEffects cleared old links. Audio Matrix now lets those links settle and checks all eight playback and monitor ports on each new 7.1 channel.
- [Saved routes](docs/guide.md#saved-routes) wait for a busy channel to become idle before repairing missing inputs. When rules conflict for the same playback connection, the last saved rule wins.
- Fixed a false route warning when a paused app has all its links but PipeWire is waiting for playback to resume. Missing and failed links still trigger checks.

[Compare v0.4.2 with v0.4.3](https://github.com/xstasy/audio-matrix/compare/v0.4.2...v0.4.3)

## [v0.4.2](https://github.com/xstasy/audio-matrix/releases/tag/v0.4.2) · 2026-12-27

- The general Linux AppImage now supports [global shortcuts on KDE Plasma](docs/controllers.md#keyboard-and-desktop). With the controller running in the background, tap **F22** to select a channel, use **F23** and **F24** to adjust its volume, or hold **F22** for half a second to toggle Voice Mic mute.
- Both AppImages use Plasma’s KGlobalAccel service directly. They keep existing Plasma assignments and reconnect if the service restarts.

[Compare v0.4.1 with v0.4.2](https://github.com/xstasy/audio-matrix/compare/v0.4.1...v0.4.2)

## [v0.4.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.4.1) · 2026-12-27

- Fixed a Nodes error that could prevent moving Spotify from Media to Aux. When an idle Audio Matrix channel has lost playback ports, Nodes restores the missing inputs and connects all eight channels by speaker position. It skips repair while another player or a custom monitor connection uses the channel.
- Arctis Nova Pro Wireless, Nova Elite and Nova Pro Omni can show the headset and spare battery percentages side by side. Hover to identify each reading. GameBuds hover labels identify the left and right earbuds.
- Audeze Maxwell shows a lightning bolt below 100% when Audio Matrix detects USB-C power from this computer. Hover at 100% to see **Fully charged**. See [headset support](docs/headsets.md) for detection limits.

[Compare v0.4.0 with v0.4.1](https://github.com/xstasy/audio-matrix/compare/v0.4.0...v0.4.1)

## [v0.4.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.4.0) · 2026-12-27

- Added battery percentages beside A0 and A1 for [supported Audeze Maxwell and SteelSeries Arctis devices](docs/headsets.md). GameBuds show left and right percentages. Unavailable readings disappear.
- The headset mute switch controls Voice Mic when the headset is its active input. Software cannot override a physical mute. **Releasing the switch unmutes Voice Mic**, even after a software mute. An unmuted reading on reconnect preserves the current mixer state.
- The Mic strip pulses in the theme’s mute color when you speak during software mute while an app is using Voice Mic. The mixer follows recording paths through EasyEffects. The recording stays silent.
- Added a tray microphone that turns red while muted and green for ten seconds after unmuting before returning to the application icon.
- Added built-in icon choices for A0, A1 and A2 under **Settings → Channels and outputs**. A0 and A1 preferences follow the device.
- Added [automatic Maxwell receiver recovery](docs/headsets.md#maxwell-dongle-recovery). Audio Matrix checks the receiver directly and waits for calls, recordings and screen shares to finish. A reset can briefly interrupt other playback. Disable it under **Settings → Audio Recovery**.

[Compare v0.3.2 with v0.4.0](https://github.com/xstasy/audio-matrix/compare/v0.3.2...v0.4.0)

## [v0.3.2](https://github.com/xstasy/audio-matrix/releases/tag/v0.3.2) · 2026-12-27

- Nodes now shows the system device name for Audeze Maxwell microphones, including custom names.
- The microphone processor has a compact **Mic** card with a CPU icon. The processed output remains **Voice Mic**.
- On KDE Plasma, Nodes hides the KWin → plasmashell video preview. Webcams and screen shares to other apps stay visible, even when they share an endpoint with the preview.

[Compare v0.3.1 with v0.3.2](https://github.com/xstasy/audio-matrix/compare/v0.3.1...v0.3.2)

## [v0.3.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.3.1) · 2026-12-27

- Fixed an AppImage startup failure when PipeWire dropped a playback filter. Audio Matrix retries the affected route and keeps its saved mute setting. Setup waits for recovery before reporting missing filters.
- Moved the dB heading above the scale and aligned the smaller L and R labels with their respective peak meters. The faders have more vertical travel in compact windows.

[Compare v0.3.0 with v0.3.1](https://github.com/xstasy/audio-matrix/compare/v0.3.0...v0.3.1)

## [v0.3.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.3.0) · 2026-12-27

- Narrow windows now use icon-only channel tabs and headers, slimmer peak meters and tighter spacing. Large mixers page through playback channels while keeping Mic and outputs visible.
- The mixer can shrink vertically with spatial audio enabled. Each fader sits between its meters with the dB scale on the left. In compact Nodes views, Fit reclaims the empty Consumers column and space below the graph.
- Made Mixer, Nodes and Routing icon tabs and shortened Microphone to Mic. Meters opens in a separate window beside the mixer. Find Channels and outputs in Settings.
- Added live channel editing, icons, colors, reordering and replacement on removal. A1 and A2 can be disabled independently. Disabling A2 restores normal Discord sharing.
- Added application, executable and stream-title rules, per-stream volume and loudness normalization, and a review step for moves onto A2.
- Added right-click shortcuts, automatic login startup, MIDI Learn, Mackie Control and Linux Stream Deck adapters.
- Added continuous loudness and peak measurements, one hour of history, stereo correlation and output-delay calibration.
- Migrated to a live graph service with independent playback and Voice Mic processing slots. See [upgrade and rollback instructions](docs/development.md#upgrades-and-rollback).

Finish calls and recordings before upgrading. Quit the resident controller in **Settings** before opening the new AppImage. Review A2 sends before sharing audio.

[Compare v0.2.1 with v0.3.0](https://github.com/xstasy/audio-matrix/compare/v0.2.1...v0.3.0)

## [v0.2.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.2.1) · 2026-12-26

- Fixed all mixer strips blinking **Offline** when a USB or S/PDIF output lost its supported formats. Audio Matrix now requests a graph rate and leaves hardware negotiation to PipeWire. The menu reports the actual device rate.
- Fixed Game audio reaching Voice Mic with no input selected on Ubuntu 24.04. The disconnected capture starts with automatic linking disabled and rejects fallback links from monitors and microphones.
- Hid the internal AudioMatrix player and its cable in Nodes. The player keeps Discord A2 capture active in the background.
- Added one targeted retry when an AppImage launch finds missing mixer filters after startup.
- Applied device removals included in PipeWire snapshots and retried partial updates during device changes.
- Kept the microphone gain readout at a consistent size across negative, zero and positive values.
- Added a [user guide](docs/guide.md), [build instructions](docs/development.md) and screenshots of live routing and processing.

[Compare v0.1.0 with v0.2.1](https://github.com/xstasy/audio-matrix/compare/v0.1.0...v0.2.1)

## [v0.2.0](https://github.com/xstasy/audio-matrix/tree/v0.2.0) · 2026-12-26 · Withdrawn

Use v0.2.1 for the changes below. The v0.2.0 downloads were withdrawn after a device discovery failure.

### Playback

- Choose Auto or a fixed sample rate for A0 and A1. The device menu shows available bit depths and the active format. Auto raises the rate for higher-resolution playback and waits for idle before lowering it.
- Playback EQ and spatial processing follow the mix rate. Voice Mic stays at 48 kHz.
- Reserve one output for a stereo player with strict bit-perfect playback. This temporarily removes its other routes, including A2. Lower the hardware volume first because this mode bypasses software gain, EQ and spatial processing. Incompatible streams stay silent.

### Nodes

- Pin a bus to monitor each send independently. Combined bus cards show stereo meters, send switches and consistent colors across themes.
- Move several cards with Ctrl+click, snap to edges or sockets, align a cable's input to its output and hide unused nodes. Restore hidden nodes in Settings.
- Follow EasyEffects processing on separate Mic and Playback cards. Disconnect and Delete now require a specific connection. Fixed blocked drops beside Stream.

### EQ and Voice Mic

- Save, update and revert personal presets in separate microphone and playback libraries. All 13 EQs keep independent curves. New setups start flat.
- Added Recommended and Walkie Talkie microphone presets, a low-cut filter and a full-width band editor. Smoothed preset changes and fixed the shading below the EQ curve.
- Improved speech preservation in RNNoise Light, smoothed the gate and compressor, and reduced delay after missed DeepFilterNet frames. The limiter now accounts for the full +2.5 dB microphone boost.

### Discord and recovery

- Added a silent player and WirePlumber rule to keep Discord system audio on A2 when apps pause or close. **The full A2 mix is shared.** Check sends before sharing.
- Automatic recovery checks the A2 files, player and links every 20 seconds. It defers WirePlumber restarts during active calls and shares. Avoided redundant device format changes that could disrupt Discord device discovery.

### Packaging and compatibility

- Both release AppImages use the host PipeWire library and modules. Removed the legacy Python helpers and moved routing and recovery tests to C++ and QtTest.
- Both builds passed routing and 24-bit/96 kHz tests on PipeWire 1.6.12. The Discord A2 rule uses the [WirePlumber 0.5 configuration format](https://pipewire.pages.freedesktop.org/wireplumber/daemon/configuration/migration.html).
- On Ubuntu 24.04 with PipeWire 1.0.5 and [WirePlumber 0.4.17](https://packages.ubuntu.com/noble/wireplumber), the mixer launched on X11 and Wayland and mixed at 96 kHz on a virtual output. Separate tests failed for default routing, strict bit-perfect playback, filter port setup and surround downmixing.
- **Check Voice Mic before calling or streaming.** In the Ubuntu 24.04 test with no microphone selected, WirePlumber connected the Game monitor to Voice Mic.

[Compare v0.1.0 with v0.2.0](https://github.com/xstasy/audio-matrix/compare/v0.1.0...v0.2.0)
