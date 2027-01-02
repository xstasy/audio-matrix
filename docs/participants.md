# Fluxer voices

Use the **Fluxer voices** tab in Audio Matrix to change how individual callers sound. It is the person and waveform icon next to Visualizer. The controls apply to incoming voices before they reach Chat. Your microphone and screen audio have separate paths.

## Latest Fluxer patcher

[Download Fluxer Audio Matrix Patcher 0.1.1 for Linux x86-64](https://github.com/xstasy/audio-matrix/releases/download/v0.6.0/Fluxer-Audio-Matrix-Patcher-0.1.1-x86_64.AppImage) · [Source and build instructions](https://github.com/xstasy/audio-matrix/releases/download/v0.6.0/Fluxer-Audio-Matrix-Patcher-0.1.1-source.tar.gz)

This optional installer adds **Fluxer (Audio Matrix)** with a separate profile for individual caller controls. The standard Fluxer client already works with Voice Mic and A2 screen sharing.

You’ll need an unpacked stable Fluxer desktop installation, GTK 3, PipeWire and glibc 2.38 or newer. Make the patcher AppImage executable, open it, confirm the Fluxer folder and click **Install**.

## Join a call

Open **Fluxer (Audio Matrix)** to show the tab. It disappears when the client exits. In Fluxer’s voice settings, set **Participant audio** to **Detect Audio Matrix** and join a voice channel. The regular Fluxer client continues to use its own playback. Only callers with individual voice streams appear on this tab.

In **Nodes**, each caller appears by username. Use **Ctrl+K** to find a caller by username, user ID or stream title. Hover over the row for the full PipeWire stream title, user ID and current destination. **EQ** marks a caller with the equalizer enabled. **FX** marks any other enabled processing, including external plugins. An amber **!** means the settings are unavailable, processing has a warning or the caller is waiting for Chat. Hover to see gain, mute, effect names and warning details. The two meter rows show that person’s left and right input before effects. The switch turns the caller on or mutes them in Audio Matrix. Muting clears their meter and leaves the effects and Chat connection in place. A managed caller has one read-only cable to Chat. Adjust that caller in **Fluxer voices**. Standalone PipeWire streams remain editable in Nodes.

Click **EQ** to open that caller’s equalizer. Click **FX** to open the first active built-in effect on the **Voice** tab. If only external effects are active, **FX** opens **Plugins** and selects the first enabled plugin. You can still drag the card from either badge.

The **Fluxer audio ×N** row combines generic playback streams from the same running client when their destinations match. Hover over it for the count. Moving or disconnecting a cable changes that route for every stream in the row. **Ungroup applications** separates the row from other apps. Named caller streams, independently identified screen audio, microphone input and the A2 capture stay separate. A stream routed to a different destination also gets its own row.

To separate watched streams from callers, connect **Fluxer audio** to **Media** or a custom channel in Nodes. You can drag the existing cable or disconnect it and draw a new one. Connecting even a single regular player saves the same mixer channel for all regular playback from that client, including notifications. This replaces earlier per-player mixer routes.

Audio Matrix restores that channel as each player appears after Fluxer or the audio service restarts, even with the panel closed. A player may briefly start on Chat. Connect to a different mixer channel to change the destination, or disconnect the saved cable to release the preference.

**Check A2 before sharing.** If Media feeds A2, viewers hear those sounds. With **Detect Audio Matrix**, individually managed voices stay on Chat. In **Normal playback**, Fluxer can mix voices into regular playback and send them to Media too. The standard and participant-enabled clients remember separate destinations.

Audio Matrix removes any extra direct playback cable from a Fluxer stream connected to that caller’s private processor. This keeps saved standalone routes from playing an unprocessed copy alongside the caller or bypassing mute. Standalone streams keep their own routes.

Each person has a volume slider and a mute button. **0 dB** leaves the processed level unchanged. Drag the slider or type a level between −60 dB and +12 dB. To silence a caller completely, select **Mute**. The button reads **Muted** until you release it.

Fluxer’s controls stay independent. If you reduce a voice in both apps, both changes apply. To hear a person again, clear both mutes and check that you have not deafened yourself in Fluxer.

## Adjust one voice

Choose **Effects** next to the caller’s name. The heading identifies the person you are editing. Switch between the following views.

- **Voice** offers RNNoise, DeepFilterNet, Vocal Cues, a noise gate, a compressor, loudness normalization and a limiter. Selecting DeepFilterNet can start a download on supported machines. Check the status next to the caller if it is unavailable.
- DeepFilterNet processes both ears in one stereo instance. If the stereo plugin is unavailable or misses a frame, both ears use RNNoise together. Voice Mic uses one mono instance.
- Under **Noise suppression**, choose **Vocal Cues** and click **Settings** to [reduce individual sounds](vocal-cues.md). The settings belong to that Fluxer user ID. Changing callers closes the editor. Buffered mode delays only that voice. The background filter uses the caller filter’s usual strength. An older service keeps using the prior filter until restarted.
- **Equalizer** uses the same parametric editor and preset library as **Mic**. The spectrum follows the selected caller’s incoming audio while this tab is visible. Drag a dot to change frequency and gain. Drag the side handles or scroll to change the width. Add or remove bands to use between 1 and 16.
- **Plugins** lists compatible LV2 and LADSPA audio effects. Type part of an effect name, select a result and click **Add**. Use **Scan** after installing new effects.

The processing order is noise suppression, gate, external plugins, compressor, EQ, normalization, limiter, then the caller’s final volume and mute. The result goes to Chat. Keep the Chat send to A2 off to exclude voices from your stream.

### Use a Mic preset for a caller

Choose **Flat**, **Recommended**, **Walkie Talkie** or one of your saved Mic presets. **EQ on** controls that caller’s bypass independently of the chosen preset. The caller keeps their own curve and preamp when they leave or change their name.

**Save as…** adds a preset to the shared Mic library. **Update** replaces a personal preset in that library. Neither action applies it to your microphone or other callers. Use **Revert** to load the current saved version into just this caller. **Reset EQ** returns the controls to Flat.

### Arrange and edit plugins

Drag plugins into order or use **Move up** and **Move down**. Uncheck a plugin to bypass it without losing its settings. **Remove** deletes that instance and its saved settings. Adding the same effect twice gives each copy independent controls.

Select an effect to change its parameters. Type a parameter name to filter the list, or change pages for effects with many controls. **Open editor** launches an available LV2 X11 editor in its own window. On Wayland this requires XWayland. You can keep using Audio Matrix controls if the editor does not open. Choosing another caller or another plugin closes the previous editor.

## Saved settings and recovery

Audio Matrix saves changes locally by permanent Fluxer user ID. A returning caller keeps their volume, mute, built-in effects, plugin order, parameter values and bypass choices, even after a username change. The caller’s row disappears when their stream closes. PipeWire tools can see the username and user ID while the stream is active.

If the Audio Matrix graph restarts during a call, voices pause and may show **Waiting for Chat**. Each caller reconnects automatically when Chat returns, with their mute, volume and effects intact. You can stay in the call and leave the participant service running.

If an effect is unavailable, the caller’s row shows a warning. Bypassing an effect keeps the caller’s saved mute and level in force. When the route to Chat or saved controls cannot be verified, the affected voice stays silent. Closing the mixer window leaves the audio service active.

Profiles are stored in `~/.config/LocalAudio/Fluxer/<userId>.json` or under the corresponding `XDG_CONFIG_HOME` directory. The panel refuses to replace an unreadable profile with defaults. If this happens, restore a known good copy and rejoin the call.

## Separate playback modes

In **Fluxer (Audio Matrix) → Voice → Participant audio**, choose **Detect Audio Matrix** to use the local participant service. Without a compatible service, a new installation uses the ordinary voice output. Once paired, a service outage pauses participant playback until reconnection so saved mutes cannot be bypassed. You can switch modes at any time.

Choose **Separate PipeWire streams** for independent playback without the service, or **Normal playback** for the original combined output. Both choices bypass Audio Matrix’s per-caller processing. The regular Fluxer client works with the mixer and A2 screen sharing without this integration.

The user service `audio-matrix-participants.service` accepts local routing requests on `$XDG_RUNTIME_DIR/audio-matrix-participants-v1.sock`. One worker per user runs the [voice effects](participant-effects.md) and feeds Chat. A stopped or unresponsive plugin worker restarts with external effects bypassed for that caller. Closing the client removes its live routes. The service keeps no recordings.

Run `ctest --test-dir build --output-on-failure -R '^participant_'` after building the participant test targets. Set `FLUXER_PARTICIPANT_BIN` to an absolute path to the optional Fluxer writer to test the real client transport in the isolated PipeWire service test.
