# Audio Matrix user guide

[Overview](../README.md) · [Mixer](#mixer) · [Routing](#playback-rules) · [Meters](#meters-and-output-delay) · [Visualizer](#visualizer) · [Controllers](controllers.md) · [Nodes](#nodes) · [EQ](#eq-presets-and-microphone-processing) · [Spatial audio](#spatial-audio) · [Fluxer](#fluxer-screen-audio-through-a2) · [Discord](#discord-screen-audio-through-a2) · [Recovery](#audio-recovery)

## AppImage installation

On first launch the AppImage adds **Audio Matrix** to your applications menu and installs and starts the Audio Matrix user services. The menu opens a saved copy of the AppImage, so you can move or delete the download. The filter service creates Game, Chat, Media, Aux and A2 Stream in the running PipeWire session. It ships its own DSP plugin, headphone spatial data and native C++ helper. A fresh setup needs a running PipeWire session with WirePlumber, the PipeWire PulseAudio server and command-line tools (including `/usr/bin/pacat`), and systemd user services. The installer also sets up [Discord system audio through A2](#discord-screen-audio-through-a2).

The services use a persistent copy of the backend under `~/.local/share/audio-matrix/appimage` or the equivalent `XDG_DATA_HOME` location. The first launch selects the default hardware output for A0 when available. Choose A1 and the Voice Mic input in the panel. The writable `matrix.conf` is stored in the same directory. Run the AppImage with `--install-services` to set up the services without opening the panel, or with `--install-desktop` to register just the shortcut. During an upgrade, `--install-services --defer-audio-restart` updates the watchdog immediately and lets the running filters and saved-route helper use the new release on their next restart.

### Updates

Open **Settings** to see the running version of Audio Matrix. Hover over the version to see the CPU target and, for AppImages, the glibc baseline.

When an update is available, select the green arrow to the left of **Meters** and **Settings** to open the update controls. Select **Check for updates** to check GitHub now. A green **Update vX.X.X available** message links to that version’s changelog. A local build can check manually and read release notes. It never downloads or replaces itself.

Official builds check once every 24 hours while Audio Matrix is running. Under **Settings → Options**, choose **Stable** or **Beta and stable**, or turn off scheduled checks. Press **Save** to apply changes. Returning to Stable waits for a newer stable version. Checks keep your CPU target and skip builds that need a newer glibc.

Open the installed copy from the applications menu to use **Download**. You can also enable **Download updates automatically** under **Options**. This is off by default and applies to future checks. The panel verifies the release signature, downloads changed blocks and checks the completed AppImage. Downloads run while you use the mixer. A read-only copy can still check for updates and show the changelog.

The percentage includes blocks reused from the installed AppImage, so it can start well above zero. When verification finishes, choose **Restart to Update**. You can save or discard pending Settings edits, or cancel and keep using the current version. Closing the window keeps the download in the tray. Quitting the resident panel discards the staged download.

Once the new panel starts, Audio Matrix automatically restarts the audio graph and Fluxer participant service. Audio pauses briefly while the new filters load and callers reconnect. The defaults service keeps running.

To keep audio running during a call, clear **Restart audio and Fluxer voices with this update** before choosing **Restart to Update**. This applies only to that update. New filters then take effect the next time the services start. When updating from v0.9.0, the old panel has no checkbox, so wait until after your call to install if you need uninterrupted audio.

The installer keeps `Audio-Matrix.AppImage.previous` beside the installed AppImage. If the new version fails to start, Audio Matrix restores and opens the previous version. Settings shows the result.

## Mixer

The navigation icons open **Mixer**, **Nodes** and **Visualizer**. [**Fluxer voices**](participants.md) appears while a compatible Fluxer client is running. Hover over an icon to see its name. A badge on the Settings gear shows pending A2 approvals. The channel tabs open their EQs, and **Mic** opens microphone processing.

As you narrow the window, each strip fits its name independently. Compact strips show names below their icons. A name that would need type smaller than 12 pixels gives way to the icon. Tabs can switch to icons separately. Hover over an icon to see its full name. The crossfader and its selectors disappear only when the tab icons need their space. Your mix, assigned shortcuts and headset battery indicators stay active. If the icons still do not fit, use **•••** to open any playback channel’s EQ.

The mixer keeps Mic, all enabled outputs and up to four playback channels visible. With only Game and Chat and a single output, the strip row needs just 341 pixels. The default eight strips need 677 pixels. If you have more than four playback channels, the mixer shows as many as fit. Use **Previous** and **Next** for the rest. Mic and the outputs stay in place. Selecting a channel with **F22** brings it into view and keeps it visible as you resize.

The window stops shrinking when the visible strips or toolbar need the remaining space. Opening a wider tab temporarily expands the window. Returning to Mixer restores its previous width where space allows.

Compact strips can narrow to 83 pixels. At that width each peak meter keeps 5 of its usual 9 pixels, leaving room to grab the fader. Fine gray lines separate Mic gain and the stereo readings from the faders. Custom channel colors appear on the channel icons.

Click a channel header to choose applications or devices. The power button mutes the whole channel and preserves its sends. The other buttons control individual outputs. Hover for the destination. A muted send has a slashed icon and a red or pink light. The button edges keep their metal finish when you click them or move focus with Tab.

The small playback buttons stay square at every strip width. A0 and A1 come first, followed by Mute and Stream (A2). Disabled outputs are omitted. When the square buttons would be narrower than 26 pixels in one row, they form a two-row panel. If the space between the screws would make the buttons smaller than 31 pixels, the panel moves above the screws and closer to the readings. The Mic and output buttons match the panel height. Each button keeps its own status light, including on HDR displays.

### EasyEffects before Voice Mic

In EasyEffects, open **PipeWire → Device Management**, turn off **Use default input** and select **Audio Matrix Processed Mic**. Keep **Voice Mic** selected in Fluxer and other recording apps. Audio Matrix leaves the system defaults and EasyEffects settings alone.

Open **Nodes** during a call to check the path. Audio Matrix connects **Output level** at the bottom of the EasyEffects mic card directly to **Voice Mic**. The separate **Easy Effects Source** can stay disconnected. Both channels must be active and the chain must start at **Audio Matrix Processed Mic**.

While EasyEffects is offline, starting up or using another input, Nodes shows **Mic → Voice Mic**. This read-only cable disappears automatically when the effects chain is ready. Hover over **Voice Mic** to see which input is active. You can leave the recording app on Voice Mic throughout. Selecting Voice Mic itself as the EasyEffects input would create a loop, so Audio Matrix ignores that return.

Silence, a closed gate and mute keep the current path. The Mic fader and limiter apply once at the final output. **Mute Voice Mic for privacy** on both paths, including any lingering reverb. The mute and volume controls for Easy Effects Source only affect apps using that separate device.

### Headset and Voice Mic indicators

Open **Mixer** and speak into your unmuted mic. The **Mic** strip shows the processed **Voice Mic** signal even with no call or recording app open. A closed noise gate can keep the meter quiet. A call using the hardware input directly bypasses Voice Mic and its processing.

The Mixer uses a local capture, so the desktop may show its microphone indicator. No audio is saved. Muting, switching tabs, minimizing or closing to the tray stops the Mixer’s capture. It resumes automatically when the Mixer is visible and Voice Mic is available and unmuted. A call or a Visualizer using Voice Mic can keep the mic active independently. The Mixer and Visualizer share one capture and neither counts as a call.

When a USB or Bluetooth mic disconnects, Audio Matrix keeps your selection and stays silent. As soon as PipeWire reports the returning mic’s audio port, Audio Matrix checks its connection to **Voice Mic**. If the mic is still starting up, it retries once a second until the link is ready or the mic disappears. These checks leave mute and playback alone. Selecting a different mic or disconnecting the input in Nodes takes priority. To retry manually, choose the same mic again in **Mixer → Mic**.

To check a reconnect, run `journalctl --user -b -g 'mic-recovery' -o short-precise`. Find `trigger=port-returned`. The port event includes the time offline in milliseconds. On the linked event, `elapsed_ms` measures time from the first observed returning audio port to link confirmation. USB startup before that port appears and the time to the first audible sample are outside this measurement.

- `direct_link=yes` means Audio Matrix created and verified a link. A separate `event=recorder-linked` indicates a repair between Voice Mic and a recorder.
- `move=accepted` means Pulse accepted an Audio Matrix request to move the capture. WirePlumber can own the resulting link, so ownership alone cannot prove what caused it.
- `owner=wireplumber direct_link=no move=none` means that check found a WirePlumber link already in place. Check for other repair attempts in the same interval. A paused link or suspended Voice Mic can be idle. Check `voice_mute` and the latest headset mute event if the mic stays silent.

Hover over the battery icon beside a Maxwell or Arctis output in the top bar to see the exact percentage. The fill tracks the reported charge. If the headset also supplies the Voice Mic input, moving its physical mute switch updates the mixer. **Releasing the switch unmutes Voice Mic**, including after a software mute. Software controls cannot undo a physical mute. See [headset compatibility and USB access](headsets.md).

When an app is recording from Voice Mic, speaking during software mute makes the Mic strip pulse in the theme’s mute color. The recording stays silent. The tray shows a red crossed mic while muted and a green mic for ten seconds after unmuting, then returns to the Audio Matrix logo.

### Channels and outputs

Open **Settings → Channels and outputs** using the gear at the top right. Game and Chat are fixed. Select Media, Aux or a channel you created to change its name, icon, color or position. **Add** offers 12 icons and a theme color or custom color. You can have up to 32 playback channels. A new channel starts with A2 off.

- **A0** is your main output. Clear **A1** to release the second device. Clear **A2** to remove the stream output and restore native capture in Fluxer and Discord. You can disable both. Disabled outputs keep their device and processing settings.
- Under **Active outputs**, choose **Auto** or a built-in icon for each output. A0 and A1 icons follow their devices when swapped. A2 keeps its own preference. Applying only icon changes keeps audio running and preserves spatial settings.
- **Apply** makes the change while audio is running. End any Discord screen share before changing A2. A detected active share blocks that change. End bit-perfect playback before changing the number of channels or disabling its device.
- **Remove** shows the affected streams and connections. Choose a replacement even if a player is temporarily idle. The panel asks before moving private audio to a shared destination. Recording connections from the removed bus are disconnected. Keyboard and MIDI bindings are cleared. Reassign any Stream Deck actions in the host. Apply one removal at a time.

### Keyboard, MIDI and Stream Deck

Right-click a Mixer control to inspect, assign or clear a shortcut. Each fader has **Volume +** and **Volume −** actions. Tap **F22** to cycle through the playback strips and enabled outputs. **F23** lowers the selection by 1 dB and **F24** raises it by 1 dB. Where the desktop supports key releases, holding **F22** for half a second toggles Voice Mic mute.

Installed copies start the controller at login by default. Closing the window keeps the controller, routing and pinned meters running. Use **Settings → Quit Audio Matrix** to exit the controller. The audio services keep running. See [Shortcuts and hardware controls](controllers.md) for login settings, desktop conflict checks, MIDI Learn and both Stream Deck plugins.

Some KDE keyboard layouts map the physical F22 and F23 keys to touchpad shortcuts. If KDE intercepts them, **Use F13-F24 as usual function keys** in the advanced keyboard options (`fkeys:basic_13-24`) maps those keys to F22 and F23.

The thin markers show held peaks. Each number below a meter tracks its live level in dBFS. A0 and A1 show the signal after their individual output faders. Muting an output or dragging its fader below −60 dB to the bottom stop clears both the live level and held peak. Hover over a fader to see its gain, or double-click to reset to 0 dB (unity gain). Only the microphone goes above 0 dB. Its maximum is 1.33 times the signal amplitude, displayed as +2.5 dB. With the limiter on, the ceiling applies to Voice Mic sample peaks including this boost. Turning the fader down attenuates the limited signal.

## Playback rules

Fluxer can open extra playback streams without specifying an output, even when you select Chat in Fluxer. Audio Matrix routes these streams to **Chat** by default. Explicit destinations, custom playback rules and manual routes still take priority. Keep Chat’s A2 send off to exclude callers from the stream mix.

Connecting **Fluxer audio** to a mixer channel in Nodes [remembers the destination across restarts](participants.md#join-a-call). Dragging a cable and drawing a new one both work. Individually managed callers keep their Chat route.

Open **Settings → Routing** to manage playback rules in a separate window alongside the mixer or Nodes. Closing Routing leaves automatic rules, stream processing and pending A2 decisions active. You can assign a shortcut by right-clicking the Routing button in Settings.

Choose **Add rule** or select a playing stream and choose **Rule from stream**. Enter any combination of application name, executable filename and part of a stream title. All filled fields must match. Names and filenames match exactly, ignoring case. More matching fields win, followed by the longer title match. **Move up** and **Move down** break remaining ties. The lower table shows each live stream, the winning rule and the current route.

For example, send Firefox to Media and add a second Firefox rule with **Stream contains** set to `Team Call` and **Channel** set to Chat. Keep Chat off A2. If the browser exposes separate titled streams, the call goes to Chat. If it mixes several tabs into one stream, Audio Matrix cannot separate them. Keep the whole browser private when a shared stream may carry a call.

WirePlumber 0.5 or newer with the Audio Matrix policy handles initial routing. A generic title that could match a private app-specific rule can start on that private channel while the title is unknown. The resident panel rechecks changes. If moving a stream would add it to A2, **Settings → Routing** shows a pending count and keeps the previous route until you select **Allow on A2** or **Keep private**. This also applies while the window is closed. **Resume automatic** releases a manual choice. Explicit destinations, saved Nodes connections and bit-perfect reservations can take precedence. Edit saved connections in Nodes.

If the policy warning appears, the first audio can reach the default output before the panel sees the stream. Private gain filters also lack their WirePlumber ownership check in that configuration. Avoid sharing until you have verified the route and the policy. A title alone cannot identify a stream that has no title yet.

| Volume choice | Behavior |
| --- | --- |
| Leave unchanged | Follow the application's own level. |
| Set starting volume | Set a per-stream gain in dB. Adjust **Stream trim** afterward without changing other apps or their saved levels. |
| Normalize continuously | Adjust gain toward a LUFS target. Manual trim stays separate. The processor limits boosts and reduces gain near full scale. **Limited** means there may be too little headroom to reach the requested level. |

Volume processing requires the matching `voice.so`, a PipeWire stream serial and the resident panel. Nodes displays a processed stream's connection as read-only. Use **Settings → Routing** to change it. Individual peak protection cannot prevent clipping when several streams are mixed.

## Visualizer

Open the sparkle tab for a live view of **Aux**. Move the pointer to reveal the toolbar. Select the current visual’s name or press **Ctrl+F** to browse by category or search. Press Enter to choose a result. Select **Settings** to change presets, color, speed, zoom, brightness or sensitivity. The wave button beside a slider links it to an audio signal. A negative depth reverses the direction. **Save as…** stores a personal preset for this visual.

**Frame rate** defaults to **Follow Settings**. It uses **Settings → Meter performance**. On High, a detached visual follows its own screen, even if the Mixer sits on a different one. Pick **Match display** to use the display rate regardless of the meter preset. Both modes use the exact rate you enter in [Display override](#mixer-meters-themes-and-hdr-indicators) when enabled. To set a fixed target for all visuals independently of the Mixer, choose an FPS value or **Custom…**. **Speed** controls motion independently of frame rate. Actual frame rates depend on the display, the effect and GPU load.

Click the star next to a visual to keep it at the top of the browser. Drag a starred row to change its position. With the list focused, **Space** toggles the star and **Alt+Up** or **Alt+Down** moves the selected favorite. The tab and detached window share your saved order.

Star two or more visuals, then click the crossed arrows beside the visual’s name to **Shuffle favorites**. Set **Interval** and **Fade time** in Visualizer **Settings**. Each favorite plays for 30 seconds by default, then blends into the next for 5 seconds. Both visuals keep moving and responding to audio during the fade. [Shuffle preferences](visual-settings.md) follow you across the tab, detached window and fullscreen.

**Settings → Now playing** defaults to **Flying + cover**. The artist and title float beside a tilted album cover at the bottom left. A second player appears at the bottom right. The lettering stays in its corner, leaving the center clear. Choose **Static + cover** for still text, **Flying text** to hide artwork, or **Off** to hide both.

Only MPRIS players on your selected audio routes appear. If you select Aux and Media, both can contribute a track. Pausing or muting one removes its track.

Use **Pin** on the browser or settings panel to keep it open beside the visual. At narrow widths, open one panel at a time. Click the picture to dismiss floating controls.

Choose **Settings → Theme** in Audio Matrix and click **Save** to update the toolbar, panels and menus in both the tab and the separate window. The visual keeps its own colors.

Right-click the picture or select the source name to combine channels. For example, leave Aux checked and add Media. Choose **Follow mixer**, **Normalize sources** or **Independent visual gain**. Use **Override for this visual** to give one visual its own mix. Selecting **Voice Mic** activates processed mic capture while a visual is visible. You must select it again after restarting the app. See [audio levels and privacy](visual-audio.md) and [saved preferences](visual-settings.md).

Double-click the picture or press **F11** for fullscreen. Use the arrow menu to choose a monitor by name, pixel resolution and refresh rate. At 110% desktop scaling, a 4K display still shows **3840 × 2160**. If the desktop does not report an active pixel mode, the menu omits the resolution. The diagonal arrow opens a resizable window. On Wayland with multiple displays, a normal window can appear briefly while the desktop places it on the selected display. On desktops that decide window placement, move that window to the desired monitor before entering fullscreen. You can switch back to Mixer or hide the main window and keep the separate visual running. You can also edit presets and sources from the main Visualizer tab. **Esc** dismisses a floating panel first, then brings the picture back to its tab. Closing the separate window also returns it.

These are independent live interpretations of the [BeamTracer catalog](https://beamtracer.com/docs/viz/visualizer-categories). Effects, controls and preset values can differ. Visualizer uses live audio, with no song files, transcription or MIDI input. Text effects use editable text. The optional track display can fetch artwork from the HTTPS address supplied by the player. See the [rendering notes](visual-engine.md) for technical details.

## Meters and output delay

Use **Meters** beside the Settings gear to open a resizable window alongside the mixer. Close it or press the button again to hide it. Metering continues for every enabled output. Use **Pin another channel** to monitor a playback channel or Voice Mic continuously. Pinning Voice Mic alone leaves it idle until the Mixer, Visualizer or a recording app activates it. Pin choices are saved separately from Nodes. The controller retains the last 60 minutes of numeric readings and events in memory. It discards audio samples after processing. **Reset readings** clears the selected meter. Quitting the controller clears the history.

- Use **Short-term** LUFS to compare the last three seconds of two mixes. **Momentary** covers 400 ms. **Integrated** measures from start or reset. **Range** describes loudness variation in LU.
- **True peak** estimates peaks between samples in dBTP. The event table distinguishes these from sample overs and runs of three or more samples at the digital limit. Each event shows the time, channel and highest level for that second. An overload warning cannot establish whether a device or encoder actually clipped.
- **Correlation** compares left and right. Values close to −1 warn of cancellation when summed to mono. Mono sources have no stereo correlation reading.

In **Output delay**, compare A0 and A1 while sound is playing. Use the estimate to delay the faster path, then fine-tune by ear with **Compare A0 + A1**. For example, a 90 ms path and a 10 ms path need 80 ms of added delay on the faster path. PipeWire may have no latency report or miss buffering in a wireless device. Set delays from 0 to 1,000 ms. Physical devices and profiles have separate saved offsets. A2 has its own offset.

Record the flash and click together to calibrate video capture. **Test A2** asks before playing five clicks into the stream. If audio is already late at zero delay, add video delay in the capture application. Direct connections, bit-perfect playback and the spatial listening preview bypass the mixer delay.

## Output format

Click **A0** or **A1** and choose **Sample rate**. Leave **Auto** on to follow playback or pick a fixed rate for that device. Each entry shows the highest PCM precision available at that rate. The header tooltip and the menu show the current device format. An idle device has no verified active format.

Auto raises the rate when higher-rate audio joins the mix. It waits for all playback on that route to stop or pause before lowering the rate. When the source rate is unsupported, Auto uses the next higher rate or the device maximum. For example, 44.1 kHz music on the Maxwell USB dongle plays at 48 kHz. A rate change may briefly interrupt audio.

PipeWire negotiates the device format. A fixed rate requests a processing clock. The menu shows the actual hardware rate and reports any difference. When two outputs share a clock, a fixed request takes priority over Auto, and the higher of two supported fixed requests wins.

Unrelated outputs can run independently. Active shared buses or recording routes may require one processing rate. The mixer can convert at an output that needs a different rate. A 96 kHz hardware readout alone cannot establish that an app sent 96 kHz audio. The S/PDIF menu reflects the current system profile. A receiver and its active PCM path must both support the chosen format.

**Bit-perfect playback** reserves one output for one live stereo stream. Lower the hardware volume before starting. This mode bypasses software gain, EQ and spatial processing and temporarily removes the selected player from other routes, including A2. It checks the app stream, device rate, clock, gain and sample precision. An incompatible format or lost stream blocks playback. Use **End bit-perfect playback** to restore the previous connections. Select the player again if it opened a new stream. These checks cover the host audio path. They cannot verify how a player decoded a recording or what a wireless headset or receiver does internally.

The defaults helper runs the format controller even when the panel is closed. Preferences live in `~/.config/LocalAudio/Playback.ini`. The controller leaves the global PipeWire rate setting alone.

### Mixer meters, themes and HDR indicators

Choose **Settings → Theme** and click **Save** to switch between Original, Tokyo Night, Gruvbox, Midnight Violet and Carbon Dark. Carbon Dark uses a true-black background, light text and subdued controls. Its meters fade from dark to light gray, with amber and red near the top.

Peak meters are the default. Enable **Settings → Show spectrum analyzers in Mixer** and click **Save** to see frequencies beside each fader. The left and right fills, L/R labels and peak readings follow the selected theme. Carbon Dark uses two shades of gray. Voice Mic is mono, so both sides show the same signal. Surround buses use the same stereo downmix as the peak meters.

Read from 20 Hz at the divider above the peak readings to 20 kHz at the top, or hover over a spectrum to see the frequency. Each spectrum starts at the edge of the square-cornered track and spreads outward as the signal rises from −80 to 0 dBFS. The fader cap fits the full width of the track. The value above the fader shows its gain even in silence. The readings below show the two signal peaks. Switching views keeps your gain, mute and routing settings.

**Settings → Meter performance** sets one refresh target for the Mixer, Nodes, EQ spectrum, speaker rings and Visualizer when it follows Settings. Drag the slider to see the current target, then click **Save**. **High** follows the display the window is on, including changes to that display’s refresh rate. If you previously chose a fixed rate under **Meter refresh**, it stays fixed until you move the slider.

| Preset | Refresh target without override | Mixer spectrum detail |
| --- | --- | --- |
| Low | 30 Hz | Standard |
| Medium | 60 Hz | Standard |
| High (default) | Current display | Extra bass |
| Very High | Twice the display rate, up to 1,000 Hz | Extra bass |
| Ultra | 1,000 Hz | Extra bass |

Enable **Display override** under **Meter performance**, enter **30–1,000 Hz** and click **Save** to keep the same target for every preset. The slider still sets Mixer spectrum detail. For example, with a 144 Hz override, moving from **Medium** to **High** adds bass detail while both target 144 Hz. Enable **Show spectrum analyzers in Mixer** to see the difference.

Clear the override to restore the selected preset’s normal rate or your previous fixed rate if you kept the slider in place. This setting leaves the monitor’s refresh rate unchanged.

Standard matches the parametric EQ’s frequency resolution. Extra bass separates nearby tones below about 200 Hz by listening over a longer window, so the bass display responds a little later. On a 60 Hz screen, Medium and High have the same target but different bass detail. The EQ’s own detail and audio playback stay the same.

Higher targets use more CPU, especially with many active channels. The display and system load limit how many updates you see. Numeric signal readings update about eight times per second.

On KDE Wayland, the panel uses the active screen's HDR setting for the lit meter segments, peak markers, fader lines and button lights. Spectra stay in SDR with the rest of the interface. Launch with `MATRIX_DISABLE_HDR=1 ./panel` to use only the Qt renderer.

## Nodes

Open **Nodes** beside Mixer to follow live PipeWire connections from **Applications** through **Buses & sends** to **Outputs** and **Consumers**. Apps appear automatically, including streams without an assigned bus. Apps on the same bus share a card and keep their own sockets. Microphone and video lanes appear when their devices or apps are available.

When you leave **Nodes** or hide the panel, the graph view finishes any pending cable edit and pauses its monitor. The defaults service keeps restoring saved routes in the background. Even if you switch back immediately, cable editing waits for a fresh graph.

Select a bus to highlight its inputs and enabled sends. The route summary appears above the recording apps in a wide window. It moves to the footer in narrow windows or when a card occupies that space. Pin a bus to keep its destinations and meters in view while inspecting another route. Unpin it to follow the selection again. The footer identifies the current selection even when a different bus is pinned.

The stereo meters on an output show its combined signal. Each summary meter shows just that bus’s send, using the stronger stereo peak after its effects and before the output fader and mute. An empty meter means silence, a dash means no recent samples, and **Offline** means an endpoint is unavailable. Game stays blue and Chat purple. The other channels use their default or chosen color.

| Action | Control |
| --- | --- |
| Add a destination | Drag from the round socket on the right of a row to a compatible input on the left of another row. |
| Move one connection | Drag the cable itself onto a new input. Drop on empty space or press Esc to cancel. |
| Disconnect one route | Select a cable, an enabled destination label or a summary row. Press Delete or Backspace, or click **Disconnect**. A bus selection alone cannot disconnect anything. Right-click a shared socket to choose a specific connection. |
| Toggle a mix send | Click the switch beside A0, A1 or A2. Mixer and Nodes share that setting. |
| Rename a node | Right-click its row and choose **Rename…**. Use **Reset name** or save a blank name to restore the original. Names stay local to Nodes. Search finds both names, and Fluxer nicknames follow the caller across reconnects. Renaming an output also labels its send switches. |
| Record a bus directly | Drag from the monitor socket on the divider inside the bus card to a recording app. |
| Find a device or route | Press Ctrl+K and type a name. Enter locates the next match. |
| Hide an unused node | Right-click an unconnected row and choose **Hide**. The node reappears while connected. |
| Restore hidden nodes | In **Settings → Nodes**, check **Restore hidden nodes on save** and click **Save**. Saved positions and routes stay intact. |
| Navigate | Drag empty space to pan. Ctrl+wheel zooms around the pointer. Click the zoom percentage for actual size. **Fit**, F or 0 shows the whole graph. |
| Move a column | Drag a heading left or right to move all its cards together. Hold Shift for finer placement or press Esc to cancel. The heading follows the largest group of aligned cards when you move cards individually, zoom, resize, or reopen Nodes. |
| Arrange cards | Drag a card by its body to snap to the grid or a nearby card on any side. Hold Shift for free placement. Esc cancels the drag. **Auto arrange** resets positions without changing the audio. |
| Exchange bus positions | Drag one bus card over the center of another to preview both placements. Release to save them, move away to resume dragging, or press Esc to cancel. Each bus keeps its sends and connections. |
| Group Fluxer callers | Callers on each channel share a separate card by default. Right-click a caller and choose **Ungroup participants** to move people individually. Choose **Group participants** to move them together again. |
| Group applications | Right-click an app and choose **Ungroup applications** or **Group applications**. This includes regular **Fluxer audio**. Nodes remembers both grouping choices independently and keeps the same audio routes. |
| Move several cards | Ctrl+click each card to add or remove it, then drag any selected card. The card you grab controls snapping. An amber outline warns that a card overlaps another node. Dropping there cancels the whole move. Click empty space or press Esc after the drag to clear the selection. |
| Align sockets | Drag either card until the two sockets light up. For exact alignment, right-click the cable or its input and choose **Align input to output**. This moves the receiving card vertically if there is room. |

Microphones, cameras and other devices move independently. Cards share a grid so edges, centers and connected sockets can line up across different heights. The smaller grid steps appear while dragging. Moving or snapping cards never changes a connection.

EasyEffects has separate **Mic** and **Playback** cards. Read each chain from top to bottom. Hover over a stage to reveal its side sockets, or drag the heading to move the whole card. Easy Effects Source remains a separate device with its own sockets. The automatic [Voice Mic connections](#easyeffects-before-voice-mic) are read-only.

One cable carries the entire stream. Speakers are matched by position, including side and rear 5.1 layouts. Mono is centered and stereo stays on the front pair of a surround bus. Direct routes to narrower layouts use a PipeWire downmix. The twelve built-in sends retain their own EQ and spatial processing. Turning off a send disconnects its monitor input while retaining its settings. Direct app-to-device connections bypass that chain.

When EasyEffects is running, Audio Matrix starts Voice Mic and the preferred mixer channel first. It briefly waits for the effects links to settle before creating the other channels. This reduces the chance that cleanup of old links will remove new ports that PipeWire assigned the same IDs.

When a new 7.1 channel starts, Audio Matrix checks all eight playback ports and all eight monitor ports. If any disappear, it rechecks the same channel and restores its layout in place when idle. It leaves connected players and recorders alone. The user journal for `audio-matrix.service` shows the local port counts and the missing port names.

If a playback channel loses inputs, repairing them also rebuilds its monitor ports. For a saved route, Audio Matrix waits for players and recorders to disconnect, then automatically restores the ports and checks the connection. This works with the panel closed. Removing the saved route cancels its pending repair.

When moving a cable manually, an in-use warning means the original cable stays in place. Wait for other players or recorders to disconnect and unpin the channel in **Meters** before retrying the move.

The microphone path starts at the physical input, labeled with its system device name. The **Mic** card with the CPU icon processes that input and sends it to **Voice Mic** directly or through EasyEffects. A cable from the physical microphone directly to an app bypasses processing and the F22 microphone mute.

Video cables connect compatible existing PipeWire streams. On KDE Plasma, Nodes hides the KWin → plasmashell preview without disconnecting it. Webcams and shares to other apps remain visible. Start screen sharing in the app first. If the share is replaced or a saved source is ambiguous, reconnect it explicitly to avoid sending the wrong window.

### Saved routes

Nodes saves external connections and deliberate removals in `~/.config/LocalAudio/Nodes.json`. The defaults service checks these choices when apps or devices return, including when the panel is closed. An unplugged device does not erase its saved routes. A second patchbay enforcing conflicting connections can interfere with restoration. Card positions and hidden nodes live in `~/.config/LocalAudio/Nodes.conf`. Mixer sends and the Voice Mic input use their existing settings.

If a headset reconnect leaves a call without its saved **Voice Mic** connection, Audio Matrix restores the cable even when the call and Voice Mic stayed open. Removing the cable in Nodes cancels that saved connection. The recovery service also checks for missed events every 20 seconds. It only reconnects an app that requested Voice Mic, has a matching saved connection and has no other input.

If Audio Matrix cannot identify a saved stream safely, it leaves the route alone and shows a warning in Nodes. The defaults service keeps checking on graph changes. It logs the warning again only if the message changes or the problem clears and returns.

When a playback rule identifies one specific stream from a previous PipeWire session, Nodes keeps the rule on disk and skips it without a warning. General playback rules still apply. If the session cannot be verified or multiple live streams match a general rule, Nodes still warns you. Screen shares and recording routes keep their existing safeguards.

Nodes remembers where you move a card, even after you restart Audio Matrix or other cards appear. An individual app returns to its saved spot when it starts again. Fluxer callers keep their positions after a name change. The horizontal dividers move as you add or remove virtual channels. Cards moved within Mic or Video follow that section. Drag a card outside its section to keep it at a fixed graph position. If a stack grows or a heading gets in the way, Nodes finds temporary space and restores your placement when the space clears. **Auto arrange** clears saved positions, including those for absent apps, and leaves your audio routes alone.

PipeWire can leave a paused app’s audio links in `init` until playback resumes. Audio Matrix accepts the route while the app is idle or suspended if every expected channel is connected and no link reports an error. It checks the links again on the next routing update. Missing channels and failed links still trigger repair or a warning.

If several rules connect or disconnect the same app playback stream and destination, the last one in the file wins. Different stream IDs and destinations keep their own rules. Audio Matrix ignores superseded rules on startup and removes them the next time it saves a routing change.

The graph uses `stdbuf`, `pw-dump`, `pw-link`, `pw-cli`, `pw-loopback` and the PulseAudio command-line tools. If upgrading an already running source installation, reopen the rebuilt panel and reload the defaults helper with `systemctl --user restart audio-matrix-defaults.service` or log in again. The helper runs independently of the filter service.

## EQ presets and microphone processing

### Chat output effects

Open **Chat** and choose **A0**, **A1** or **A2**. Each output remembers its own noise suppression, noise gate, compressor and limiter. All four start off. The gate, compressor and limiter each have their own enable checkbox. Set the gate threshold, compression threshold and ratio, and limiter ceiling beside the EQ graph.

Choose **RNNoise**, **DeepFilterNet** or **Vocal Cues** under **Noise suppression**. For [Vocal Cues](vocal-cues.md), click **Settings** to choose the sounds, levels, overlap rule and buffering for that Chat output. Switching outputs closes that editor. DeepFilterNet uses the stereo plugin with RNNoise during startup or missed frames.

These controls affect the combined stereo Chat mix after spatial processing and EQ and before output delay. A reduction affects everyone audible on that output at that moment. To filter only one Fluxer caller, use [their Voice effects](participants.md#adjust-one-voice). Both stages can run together. Other buses, Voice Mic, direct routes and the choice of what goes to A2 are unchanged.

Chat effects run at 48 kHz. At other graph rates an enabled output converts to 48 kHz and back, which adds a small delay. Turning all four effects off bypasses this conversion.

### EQ and microphone controls

The **Mic** tab has one EQ. Every playback channel has an independent EQ for each enabled output. New EQs start **Flat** with 0 dB preamp. Upgrades retain existing settings, including the original ten gains and preamp. The legacy maxwell, spdif and stream keys still identify A0, A1 and A2.

Choose a **Preset** to load a copy of its bands and preamp into the selected EQ. Playback channels share a library of personal presets. The microphone has a separate library and two additional built-ins. **Recommended** rolls off rumble at 40 Hz and adds warmth. **Walkie Talkie** emphasizes the midrange. Their preamps are set to −5.5 dB and −10 dB respectively to leave room for the boosts. The graph shows the combined filter response before preamp gain.

Edits apply immediately and persist on the selected EQ. **Save as…** creates a personal preset. **Update** replaces a personal preset while leaving copies on other outputs alone. **Revert** reloads the saved preset. **Reset EQ** loads Flat. Built-ins are protected. Loading a preset leaves the EQ on/off switch, microphone effects, spatial settings and routing unchanged.

Each EQ supports 1–16 bands. Drag a dot to adjust frequency and gain. Drag either side handle outward to widen the band or inward to narrow it. You can also scroll over the dot or enter Q in the band table. A **Low cut** has a cutoff frequency and Q. Double-clicking its dot changes it to a flat peak band.

On a playback channel, right-click the graph or a band row to copy EQ, spatial settings or both. Choose the destination channel to replace its settings for the same output. For example, copying Game A1 to Chat changes only Chat A1. This explicit copy includes the EQ bypass state. Routing, mutes and volume stay unchanged.

For natural speech, try **RNNoise → Light**. It mixes in more of the original voice during speech and suppresses more noise between phrases. Audio Matrix measures the RNNoise delay at startup and aligns the original and filtered voice before mixing them. This also applies to RNNoise Light inside Vocal Cues. **Strong** uses the fully processed signal.

Enable **Voice gate** to mute breathing and other sounds during pauses. It starts off and remembers the threshold you choose. Start at the default **95%**. If breathing still comes through, raise the threshold one point at a time up to **99%**. Lower it if quiet words or first syllables get cut off.

Like [NoiseTorch-ng](https://github.com/noisetorch/NoiseTorch/blob/master/c/ladspa/module.c), the gate uses RNNoise's speech score and stays open for 200 ms after speech to protect word endings. A breath during this interval or a voiced gasp that sounds like speech can still pass.

For selective suppression, choose **Vocal Cues** under **Noise suppression** and click **Settings**. Choose which sounds to lower, how much to lower them and whether to protect speech. RNNoise starts on Light inside Settings. Turn the background filter off to use detection alone. Switching back restores the previous strength control. See [Vocal Cues timing and overlap](vocal-cues.md).

Voice gate works with all suppression engines. With suppression **Off**, it buffers 20 ms of unfiltered audio to help preserve the start of each word. Turn off both effects to remove that delay. If an update leaves the old audio service running, the Mic tab shows when the saved gate settings are waiting for a service restart.

**Noise gate** uses loudness in dB. If both gates are enabled, a sound must pass both. The compressor uses a short RMS window and a soft knee. The limiter catches peaks after the EQ and microphone boost.

On Linux x86-64, selecting DeepFilterNet downloads and verifies the optional [DeepFilterNet 0.5.6 LADSPA release](https://github.com/Rikorose/DeepFilterNet/releases/tag/v0.5.6). The AppImage stores it as `deep.so` in its data directory. Source installations use `lv2/voice.lv2/deep.so`. RNNoise processes the mic while the download is pending, if the library fails to load or if the worker misses a frame. The two engines have different buffering delays.

## Spatial audio

Open a playback channel, choose an enabled output and turn on **Spatial audio**. Each route has its own settings. Microphone input and applications that play directly to a device are unaffected.

**Headphones** uses measured MIT KEMAR ear responses. **Speakers** uses stereo balance, arrival time, tone and reflections to suggest depth on a pair of speakers. Both produce stereo before the route gain and EQ. The main sound arrives after about 1.33 ms (64 samples at 48 kHz) with spatial processing enabled. Turning it off restores the original stereo fold.

- Drag a speaker on the map. Hold Shift to change only the angle or Ctrl for distance. Page Up and Page Down select a speaker. Arrow keys make small adjustments, and Shift increases the step to five. Hover over the level reading to see the exact angle and distance.
- Right-click a speaker on the map and choose **Mirror left and right** to link its pair. Linking copies the selected speaker’s settings to its partner. Center and LFE keep fixed directions.
- **Overall distance** changes room reflections and moves every speaker, remembering individual offsets even at a travel limit. Below 45, each speaker moves toward a more direct sound with less spill into the opposite ear and a little more vocal presence. With the default upmix, Near adds very little background ambience. Right-click the map and choose **Match all distances** to clear the offsets. **Reset spatial** restores the default layout, tuning and upmix while keeping the output mode.
- Move **Tuning** toward Performance for focused cues or Immersion for more room sound and wider stereo ambience. The processor draws ambience from sustained stereo differences and reduces it when center, LFE, rear or side tracks become active. Native surround takes priority across all apps sharing that virtual channel.
- Turn on **Full stereo upmix** for a more enveloping virtual 7.1 mix. It shares the front signal with the center, directs low bass to the subwoofer and creates separate side and rear reflections at levels comparable to the front pair. The exact levels depend on the recording. Centered mono can leave the surrounds silent, and music with little bass produces little subwoofer activity. The option starts off and is saved separately for each channel and output. The final headphone or speaker signal stays stereo.
- The rings measure each speaker’s stronger left or right peak after spatial filtering and route gain, before EQ. Select a speaker to read its level. The rings show peaks above −120 dBFS so quiet surround effects remain visible. The shared room return is separate. Linked speakers still have independent readings. The EQ analyzer below shows the combined post-EQ signal.

### Listening tests

Choose a single speaker, 360° rotation, or the stereo and 7.1 versions of the same eight-second scene. Switch scenes during playback to compare the centered voice, rain and footsteps at the same point in time. The single-speaker and rotation tests suppress adaptive upmixing.

Tests use a separate renderer connected directly to the selected A0 or A1 device. They follow that device’s volume and mute, bypass the route mute and EQ, and stay out of Audio Matrix’s A2 stream and EQ analyzer. A recorder capturing the physical device can still hear them. The rings show preview levels during playback. Changing tabs, routes or devices stops playback. A2 retains spatial processing and live meters with tests disabled.

## Fluxer screen audio through A2

In Fluxer’s Linux desktop app, select **Chat** for output and **Voice Mic** for input. In Audio Matrix, leave Chat off A2 and turn on the A2 sends for the channels viewers should hear. Check **Settings → Routing** for a WirePlumber policy warning before sharing. The integration needs the current Audio Matrix policy on WirePlumber 0.5 or newer.

In Fluxer, enable **Capture app audio** and choose **AudioMatrix [Stream/Output/Audio]**. With A2 enabled, viewers hear the **full A2 mix**. The same mix reaches viewers if you select individual apps or **Entire system audio**. Choosing **None** or turning capture off leaves the share silent. The call keeps its own mic input.

- **Mute A2** to silence the stream while keeping your mix and voice call. If A2 unexpectedly disappears, the share stays silent until it returns.
- **Disable A2** in **Settings → Channels and outputs** to use Fluxer’s native capture. The AudioMatrix entry alone carries a silent clock. Choose an app or **Entire system audio** in Fluxer for native sound. Apps previously excluded from A2 can become audible immediately. Switching can briefly interrupt audio. End any simultaneous Discord share before changing A2.
- **Check Nodes** for one read-only cable from A2 Stream to **Fluxer screen audio**. If shares overlap, only the newest active share receives A2. The previous share can resume when the newer one ends. Fluxer can keep private capture devices and feed them Chrome or other apps. Those feeds stay out of the share while its input is A2. Nodes shows the app feeds when Fluxer uses native capture and hides idle devices.

## Discord screen audio through A2

To restore Discord’s ordinary sharing, turn off **A2** in **Settings → Channels and outputs**. A new system-audio share may then include apps you previously excluded. Voice Mic remains independent. The controller recognizes active Discord captures named `discord_capture`. End sharing first, including when using a different client.

Discord A2 routing requires WirePlumber 0.5 or newer. In Discord's Linux desktop client, choose **system audio** when sharing.
This shares **the full A2 mix**. Check your A2 sends first. Keep Chat muted
on A2 to exclude other callers. Discord's voice input keeps its own route.

The AppImage installs the silent stereo player `audio-matrix-discord.service`
and a WirePlumber rule on first launch or `--install-services`. The
`A2-Stream` player stays connected to A2 and is hidden in Nodes. Discord opens a monitor for each playback stream.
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

To disable the entire policy, including initial app routing and gain-filter ownership checks, rename the WirePlumber configuration to `90-discord-a2.conf.disabled`
in the same directory, run `systemctl --user disable --now audio-matrix-discord.service`
and restart WirePlumber when it is safe to interrupt audio. Both setup and
recovery respect the disabled file. To opt back in, remove the disabled
file and run `--install-services` again.

## Audio Recovery

### Upgrading from v0.2.0

An output that lost its supported formats under v0.2.0 can leave the entire mixer showing **Offline**. Open the new AppImage to update the services. A session still reporting `Connection failure: Protocol error` from `pactl list short sinks` needs a fresh device enumeration. Finish any calls and recordings, save your work, then restart the computer. The new controller leaves live ALSA device properties untouched.

### Recovery settings

If A1 uses the onboard USB Audio S/PDIF output (`26ce:0a08`) and that output is missing at desktop login, Audio Matrix checks every 5 seconds for the first minute, then once a minute. The recovery service runs even when the tray app is closed.

Before refreshing the card, Audio Matrix checks that its HiFi profile is selected, every playback and recording device on the card is idle, and no output is reserved for direct playback. It briefly switches the card off and back to HiFi. Sound may resume at the saved volume. The mixer keeps its routes, and the audio services keep running.

Retries stop for this login as soon as the output appears, even if muted or suspended. Disabling A1 or choosing another output also stops retries. The regular health check reports any A1 routes that still need attention.

Under **Settings → Audio Recovery**, the [Maxwell dongle option](headsets.md#maxwell-dongle-recovery) waits for calls, recordings and screen shares to finish before attempting a USB reset. Other playback can briefly drop out.

While A2 is enabled, **Settings → Audio Recovery → Automatic Discord recovery** checks
the managed A2 files, service, player process and stereo links every 20 seconds.
The watchdog can restore the A2 sink, replace missing or outdated managed files,
enable a disabled player and start a stopped one. An active player with broken
links gets a second check before a targeted restart. The watchdog retries
failed player repairs after two minutes. **Recover audio services** also
runs A2 repair when automatic recovery is off.

A changed WirePlumber rule can require a brief audio interruption. Automatic
activation waits until Discord and Fluxer release voice and screen capture. If full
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
