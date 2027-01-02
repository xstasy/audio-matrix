# Changelog

## [v0.9.2](https://github.com/xstasy/audio-matrix/releases/tag/v0.9.2) · 2027-01-02

### EasyEffects before Voice Mic

- In [EasyEffects](docs/guide.md#easyeffects-before-voice-mic), select **Audio Matrix Processed Mic** as the input. Audio Matrix takes the signal directly from **Output level** and sends it to **Voice Mic**. Leave **Easy Effects Source** disconnected and keep your apps on **Voice Mic**.
- If EasyEffects stops or switches inputs, **Mic** feeds **Voice Mic** directly. The effects return automatically once both channels are ready. Hover over **Voice Mic** in **Nodes** to check the active path.

### Fluxer playback

- In **Nodes**, move a **Fluxer audio** cable or draw a new one to save one mixer channel for all regular players from that client, including watched streams and notifications. Single players and groups return to that channel after Fluxer or the audio service restarts.
- With **Detect Audio Matrix**, [individual callers](docs/participants.md#join-a-call) stay on **Chat**. In **Normal playback**, voices mixed into regular audio follow its saved channel.

After an in-app upgrade from v0.9.1, run `systemctl --user restart audio-matrix-defaults.service` or reboot once to enable route restoration with the panel closed.

[Compare v0.9.1 with v0.9.2](https://github.com/xstasy/audio-matrix/compare/v0.9.1...v0.9.2)

## [v0.9.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.9.1) · 2027-01-02

### Nodes

- Right-click a node and choose **Rename…** to give it a local name. Search finds either name. Fluxer nicknames stay with the same user when they reconnect. Choose **Reset name** to restore the original.
- Fluxer callers now share their own card per channel. Right-click a caller to group or ungroup participants independently of regular **Fluxer audio** and other apps. These choices leave your audio routes unchanged.

### Voice processing and updates

- [Vocal Cues](docs/vocal-cues.md) detects isolated coughs and throat clearing more reliably on Mic, Chat and individual Fluxer voices. Suppression continues across brief gaps in detection and releases early when speech is likely.
- Successful [in-app updates](docs/guide.md#updates) now restart the audio graph and Fluxer voices automatically. Audio pauses briefly. When upgrading from v0.9.0, wait until after your call to install. Starting with v0.9.1, you can clear the restart checkbox for an individual update.

[Compare v0.9.0 with v0.9.1](https://github.com/xstasy/audio-matrix/compare/v0.9.0...v0.9.1)

## [v0.9.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.9.0) · 2027-01-02

### Vocal Cues

- Reduce coughs, sneezes, breathing and other sounds independently on **Mic**, individual [Fluxer voices](docs/participants.md) and each **Chat** output. Choose **Vocal Cues** under **Noise suppression**, then open **Settings**. Set each sound’s level and choose how to handle speech that overlaps it.
- Choose low latency or buffered detection separately for each voice or output. Add RNNoise or DeepFilterNet for background noise. [Vocal Cues](docs/vocal-cues.md) runs locally with the included Q8 and Q4 models. One optional download installs both ONNX models and their runtime.

### Chat and voice fixes

- Each [Chat output](docs/guide.md#chat-output-effects) now has its own noise suppression, gate, compressor and limiter. For example, you can limit loud voices on A2 while leaving your headset mix unchanged.
- Fluxer callers reconnect automatically when the audio graph restarts. Their mute, volume and effects stay in place. Switching to DeepFilterNet now keeps both stereo channels together, fixing intermittent silence in one or both ears.
- Fixed a doubled microphone sound in RNNoise Light, including when used with Vocal Cues. Fluxer and Chat now account for the full RNNoise delay when applying buffered suppression and clearing audio after mute.

[Compare v0.8.1 with v0.9.0](https://github.com/xstasy/audio-matrix/compare/v0.8.1...v0.9.0)

## [v0.8.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.8.1) · 2027-01-02

### Compact mixer

- The [mixer](docs/guide.md#mixer) fits the default eight strips in 677 pixels. Mic, enabled outputs and up to four playback channels stay visible. If more playback channels are configured, **Previous** and **Next** appear when they cannot all fit.
- Playback buttons stay square. When a row runs out of room, A0 and A1 sit above Mute and Stream in a connected panel. On the narrowest strips the panel moves above the screws. Mic and output buttons match its height.
- Buttons keep their metal edges when clicked or focused. Status lights remain visible in HDR. Slimmer peak meters and fine dividers leave more space around each fader.
- Each channel name shrinks independently. If only the icon fits, hover to see the name. Wider tabs temporarily expand the window and returning to Mixer restores its width where possible.

### Toolbar

- Channel tabs take priority over the ChatMix crossfader. When the crossfader gives way to the tabs, your mix and shortcuts keep working.
- [Headset batteries](docs/headsets.md) show live levels in the toolbar. Hover to see the percentages.

[Compare v0.8.0 with v0.8.1](https://github.com/xstasy/audio-matrix/compare/v0.8.0...v0.8.1)

## [v0.8.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.8.0) · 2027-01-01

### Signed AppImage updates

- Install v0.8.0 manually once to enable [in-app updates](docs/guide.md#updates) from this release onward. **Settings** shows the running version, a manual check and a link to the available version’s changelog. A green arrow beside **Meters** opens the update controls.
- Official builds check Stable every 24 hours while running. You can include beta releases, turn off scheduled checks or opt into automatic downloads. Local builds support manual checks only.
- Downloads reuse blocks from your installed AppImage. Audio Matrix verifies the signed update instructions and the finished file, and waits for **Restart to Update**. It keeps the audio graph running and restores the previous AppImage if the new panel fails to launch.

### Headset batteries

- [Battery indicators](docs/headsets.md) now follow the mixer theme. A base station icon identifies the spare battery, GameBuds show **L** and **R**, and a bolt marks a charging Maxwell.
- Toolbar gaps adjust together in narrow windows. Changing percentages keep the crossfader in place.

[Compare v0.7.2 with v0.8.0](https://github.com/xstasy/audio-matrix/compare/v0.7.2...v0.8.0)

## [v0.7.2](https://github.com/xstasy/audio-matrix/releases/tag/v0.7.2) · 2027-01-01

### Voice Mic

- The [Mixer’s Mic strip](docs/guide.md#headset-and-voice-mic-indicators) now shows processed levels automatically when visible and unmuted, even without a recording app. This replaces **Test mic levels**. Switching tabs, minimizing or closing to the tray stops the Mixer’s capture. The Visualizer shares the same stream when it needs Voice Mic.
- The user journal now records microphone port changes, mute state, retries and verified repairs. It distinguishes a link Audio Matrix created from an existing WirePlumber link and reports capture move requests separately. Reconnect timing starts when PipeWire reports the returning audio port and ends when the link is confirmed.

[Compare v0.7.1 with v0.7.2](https://github.com/xstasy/audio-matrix/compare/v0.7.1...v0.7.2)

## [v0.7.1](https://github.com/xstasy/audio-matrix/releases/tag/v0.7.1) · 2026-12-31

### Microphone recovery

- [Voice Mic](docs/guide.md#headset-and-voice-mic-indicators) stays silent while your selected USB or Bluetooth mic is missing. When its audio port returns, Audio Matrix checks the PipeWire link immediately and retries once a second while the device is still starting up.
- Fixed a silent mic after reconnecting a headset when the audio server still reported the correct device. Audio Matrix repairs the missing link without reloading filters or changing mute or playback. You can also reselect the same mic to check the connection manually.
- Fixed lost [saved connections](docs/guide.md#nodes) from Voice Mic to an open recording app such as Fluxer, even when both ports kept their original IDs. Audio Matrix respects manual disconnections and leaves an app using a different input alone.

[Compare v0.7.0 with v0.7.1](https://github.com/xstasy/audio-matrix/compare/v0.7.0...v0.7.1)

## [v0.7.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.7.0) · 2026-12-31

### Music analysis for other apps

- Local programs can subscribe to [beat timing, tempo, levels and stereo spectra](docs/visual-socket.md) for Aux, Media or a mix of both. Subscriptions keep running when Visualizer is hidden or Audio Matrix is in the tray. The socket never selects the microphone.
- Request [guitar and singing cues](docs/visual-socket.md#guitar-and-singing) to drive animations. The local model can detect both at once and runs only on request.
- Waveform snapshots and continuous 48 kHz stereo audio are off by default. To allow recording, enable **Settings → Share Aux and Media audio samples with local programs** and save. Turning it off ends existing sample feeds.

### Voice Mic

- The optional [Voice gate](docs/guide.md#eq-presets-and-microphone-processing) uses speech probability to reduce breathing and background sounds between words. It works with RNNoise, DeepFilterNet or suppression off. The threshold starts at 95% and goes up to 99%.
- Check your processed mic without joining a call. Unmute and choose **Mixer → Mic → Test mic levels**. Muting or leaving Mixer ends the test. It saves no recording.
- Fixed a silent mic meter when an app was recording through Voice Mic but the audio server still reported the source as idle.

### Background performance

- Visualizer stops drawing frames and releases capture used only for the picture when you switch tabs, minimize, close to the tray or the desktop reports the picture hidden. A visible detached picture keeps running.
- Hidden Mixer meters and spectra stop updating even when other views or apps share their audio monitors. Pinned meters keep working. The socket computes stereo spectra only for subscribers that request them.
- Nodes pauses graph monitoring while hidden and refreshes before accepting edits. Saved routing stays active and skips unnecessary graph snapshots. Idle DeepFilterNet workers sleep until audio arrives.

### Routing fixes

- Fixed crossed Aux channels at startup by matching speakers by name when PipeWire reuses port IDs. Audio Matrix repairs crossed send links it marked as its own and leaves manual connections alone.
- Playback rules tied to an earlier PipeWire session no longer trigger a false ambiguous route warning. The rules stay on disk. Audio Matrix still warns when it cannot identify a live target safely.

[Compare v0.6.0 with v0.7.0](https://github.com/xstasy/audio-matrix/compare/v0.6.0...v0.7.0)

## [v0.6.0](https://github.com/xstasy/audio-matrix/releases/tag/v0.6.0) · 2026-12-29

### Nodes and routing

- [Nodes](docs/guide.md#nodes) remembers card positions across restarts and reconnects. Ungroup applications to place each one separately. Returning callers keep their positions after a rename.
- Drag a column heading left or right to move the whole column. Headings follow saved positions, zoom and resizing. Drag one bus onto the center of another to preview a swap without changing either bus’s sends. Mic and Video dividers make room as channels change.
- Open **Settings → Routing** alongside the mixer or graph. The Settings gear shows pending A2 approvals even when the Routing window is closed. Right-click the Routing button to assign a shortcut.

### Fluxer voices and effects

- With a [compatible Fluxer client](docs/participants.md), adjust each caller’s volume, mute and effects before Chat. Audio Matrix saves profiles by user ID and keeps its controls independent of Fluxer’s. The Fluxer voices tab appears only while a compatible client is running.
- Use the Mic parametric EQ and preset library on a single voice. Add RNNoise or DeepFilterNet, a gate, compression, normalization, a limiter and [LV2 or LADSPA plugins](docs/participant-effects.md). Reorder plugins, edit parameters in Audio Matrix or open a supported LV2 X11 editor.
- In Nodes, search by name or ID, hover for routing and processing details, watch stereo input meters and mute individual callers. Click **EQ** or **FX** to jump to the active settings. Matching generic Fluxer playback streams share one editable row.
- Managed voices use one protected path to Chat to prevent duplicate playback. Separate workers contain plugin failures per caller. RNNoise covers DeepFilterNet interruptions while the denoiser retries.

### Screen sharing and playback

- **Check your A2 sends before sharing.** With A2 enabled and the Audio Matrix policy active, Fluxer’s Linux desktop app shares the **full A2 mix** even if you select one app. Choose **AudioMatrix [Stream/Output/Audio]** in Fluxer and leave Chat off A2 to keep callers out of the mix.
- Only the newest active Fluxer share receives A2. The previous share can resume when the newer one ends. Mute A2 or choose **None** in Fluxer for silence. Disabling A2 restores native capture and can immediately expose sound from other apps. See [Fluxer screen audio](docs/guide.md#fluxer-screen-audio-through-a2).
- Fluxer playback without an explicit target defaults to Chat. Manual routes, custom rules and explicit devices still take priority.

### Visualizer and meters

- Use **Up** and **Down** on a keyboard or gamepad D-pad to [step through visuals](docs/visual-settings.md), favorites first, including in detached fullscreen. If a saved visual is unavailable, Galaxy opens and saved presets stay on disk.
- [Beat timing](docs/visual-audio.md#beat-timing) tracks tempo, beat position and confidence through compressed mixes and rhythm changes. Steady bass is less likely to trigger a false beat. Frequency mappings use FFT data before display grouping and peak decay.
- Set **Display override** in **Settings → Meter performance** to 30–1,000 Hz independently of spectrum detail. Visualizer follows the override in **Follow Settings** and **Match display** modes. Fixed frame rates stay independent.

### Recovery and upgrades

- [A1 recovery](docs/guide.md#recovery-settings) can restore a missing onboard USB S/PDIF output (`26ce:0a08`) after login when the card is idle and its HiFi profile is selected.
- Staged upgrades keep WirePlumber policy reloads deferred across subsequent launches. Automatic recovery waits for Discord and Fluxer to release active capture before applying pending changes.

[Compare v0.5.1 with v0.6.0](https://github.com/xstasy/audio-matrix/compare/v0.5.1...v0.6.0)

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
