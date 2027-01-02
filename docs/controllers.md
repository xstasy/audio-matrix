# Shortcuts and hardware controls

Open **Settings → Hotkeys, MIDI and Stream Deck** to find an action, see its assignments or copy its ID for a Stream Deck. You can also right-click a Mixer control. Faders have separate **Volume +** and **Volume −** shortcuts and an additional continuous control for a physical fader or dial.

For example, right-click Game’s fader, open **Volume −** and choose **Set or change shortcut**. A press lowers Game by 1 dB even when Chat is selected. Use **Clear shortcut** to remove only its keyboard binding. **Clear MIDI assignments** removes learned controls for the selected action. A rename or reorder keeps the bindings. A deleted action becomes unavailable to Deck plugins until you choose a new ID.

## Background operation

Installed copies start the controller at desktop login and keep it running when the panel closes. Reopen Audio Matrix to see the current mix. Turn off **Start controls in the background at login** to stop the next automatic launch. The controller setting leaves the audio services and saved routes intact. Source build directories and test executables do not register login entries.

Settings live in `~/.config/LocalAudio/Controls.ini`. The managed login entry is `~/.config/autostart/audio-matrix-controls.desktop`. Both paths follow XDG configuration settings. The installer uses the saved AppImage or the installed source panel under the user's data directory.

## Keyboard and desktop

| Desktop | What to expect |
| --- | --- |
| KDE Plasma with KGlobalAccel | Both AppImages register shortcuts with Plasma, including F22 press and release for tap and hold. Audio Matrix checks the current owner of a key before changing it. Plasma can also change the assignment in System Settings. |
| Desktop with the global shortcuts portal | Confirm assignments in the desktop dialog. The controller shows the trigger description returned by the desktop. A portal can grant a different key. |
| GNOME 46 on Ubuntu 24.04 without the portal | The controller checks standard GNOME and custom shortcuts. **No known conflict** means some shortcuts may be invisible. Press the new key during the test prompt to confirm. Canceling or timing out restores the previous entry. This path uses GNOME’s media-key schemas and `gdbus`. |
| Focus only | The panel must have keyboard focus. Check that the relevant desktop service is running and that your build includes its integration. |

F22 cycles channels. Where key release is available, hold F22 for half a second to mute or unmute Voice Mic. On GNOME 46, assign separate **Next channel** and **Mute Voice Mic** shortcuts. F23 and F24 adjust the selected channel by 1 dB. Some Linux keyboard layouts map F22 and F23 to touchpad commands. Check the keyboard layout and desktop settings if those keys never reach the controller.

## MIDI Learn and Mackie Control

1. Connect an ALSA Sequencer MIDI port. For a Mackie-compatible surface, select MCU mode on the device.
2. Right-click the Mixer control and choose **MIDI Learn**. For a physical fader use **MIDI Learn · fader or knob**.
3. Move the physical control or press a button. Check the detected device, channel and event before saving.
4. Choose the input type and enable feedback only if the same duplex port supports it.

| Mode | Input and feedback |
| --- | --- |
| Button | Note or switched CC. A nonzero press triggers once until the next release. Compatible indicators receive the mute or send state. |
| Fader or knob | Absolute CC or pitch bend. Move through the mixer’s current value to pick it up without a jump. Pickup re-arms after a change from another control. |
| Relative encoder | CC in two’s complement. 1 advances one step and 127 moves back one step. |
| Motorized fader | Absolute value with optional feedback to the motor. |
| Mackie Control | Learn strip faders from pitch bend. Feedback sends the fader position and the two-row MCU strip display on channels 1–8. Learn mute and send buttons separately as notes and enable their LEDs. |

Assign more than one controller to the same mixer action by repeating Learn. If a physical control is already in use, the dialog names the assignment that Save will replace. Reconnecting sends the current mixer state. Identically named ports are skipped until they can be identified separately. Devices that require a proprietary handshake, a separate feedback port or a different display protocol need device-specific support.

## Stream Deck on Linux

Download `Audio-Matrix-v0.8.1-Stream-Deck-plugins.zip` from the [v0.8.1 release](https://github.com/xstasy/audio-matrix/releases/tag/v0.8.1) and extract it. The `controllers` folder contains the integration for each host.

Use one host at a time for a given USB device. Both plugins read the current mix when a control appears, follow external changes and reconnect after a controller restart. Test the host’s USB permissions and device support before configuring Audio Matrix. A sandboxed host must have access to the user’s `$XDG_RUNTIME_DIR/audio-matrix-controls` socket. Give it access to that socket only. A native host avoids differing sandbox paths.

### OpenDeck

1. Install Node.js 22 or later for its built-in WebSocket client.
2. In OpenDeck, open the configuration directory from Settings. Copy [io.github.xstasy.audiomatrix.sdPlugin](../controllers/opendeck/io.github.xstasy.audiomatrix.sdPlugin) into its `plugins` folder, keeping the folder name. Restart OpenDeck.
3. Drag **Audio Matrix → Mixer control** to a key or dial. Paste the action ID in the property inspector and leave the field to save it.

### StreamController

Copy [io_github_xstasy_AudioMatrix](../controllers/streamcontroller/io_github_xstasy_AudioMatrix) into the host’s user `plugins` directory and restart the host. The integration targets the StreamController 1.5 ActionCore API. Add **Mixer control** to a key or dial, paste the action ID and press Apply.

| Control | Example ID | Behavior |
| --- | --- | --- |
| Key | `mic.mute` | Toggle Voice Mic mute. The indicator reflects the mute state. |
| Key | `bus.game.a2` | Toggle Game on A2. Check who is listening before enabling it. |
| Key | `bus.game.gain.down` | Lower Game by 1 dB. |
| Dial | `bus.game.gain` | Turn to adjust Game. The dial display follows the current gain. |
| Dial | `crossfade.balance` | Change the crossfader position. |

For a button action assigned to a dial, pressing the dial or tapping its touch region triggers the action. An absolute fader uses rotation. Use **Copy ID** in Audio Matrix for custom channels.

## Local integration and verification

The per-user Unix socket accepts one JSON object per line. Use `{"op":"list"}` to discover actions. Use `{"op":"watch","id":"mic.mute"}` for the current value and subsequent changes. Each connection can watch one action. Other operations are `get`, `trigger`, `step` with integer `ticks`, and `set` with an integer `value` in the units returned by the control. Fader gains are in tenths of a decibel. A missing ID returns `available: false`. The socket has no network listener and accepts commands from processes with access to the user’s socket.

The Qt controls test uses a temporary runtime directory and synthetic MIDI events. `node tests/opendeck.mjs` and `python3 -B tests/streamcontroller.py` simulate host callbacks. Physical devices, negotiated USB permissions, desktop key grabs and host rendering require separate checks. For each host, change pages, disconnect and reconnect, turn a dial, toggle mute from the keyboard and check the key and touch display. With two devices controlling one fader, check that a non-motorized control waits for pickup and a motor or LED update triggers no additional action.

See the [OpenAction API](https://openaction.amankhanna.me/), [StreamController plugin interfaces](https://github.com/StreamController/StreamController/tree/main/src/backend/PluginManager), [ALSA Sequencer](https://www.alsa-project.org/alsa-doc/alsa-lib/group___sequencer.html) and [desktop shortcuts portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.GlobalShortcuts.html) for integration details.
