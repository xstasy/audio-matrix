# Fluxer voices

Use the **Fluxer voices** tab in Audio Matrix to change how individual callers sound. It is the person and waveform icon next to Visualizer. The controls apply to incoming voices before they reach Chat. Your microphone and screen audio have separate paths.

## Join a call

Open **Fluxer (Audio Matrix)** and join a voice channel. The modified Linux client detects the participant service. The regular Fluxer client continues to use its own playback. Only callers with individual voice streams appear on this tab.

Each person has a volume slider and a mute button. **0 dB** leaves the processed level unchanged. Drag the slider or type a level between −60 dB and +12 dB. To silence a caller completely, select **Mute**. The button reads **Muted** until you release it.

Fluxer’s controls stay independent. If you reduce a voice in both apps, both changes apply. To hear a person again, clear both mutes and check that you have not deafened yourself in Fluxer.

## Adjust one voice

Choose **Effects** next to the caller’s name. The heading identifies the person you are editing. Switch between the following views.

- **Voice** offers RNNoise or DeepFilterNet, a noise gate, a compressor, loudness normalization and a limiter. Check a section to enable it. Selecting DeepFilterNet can start a download on supported machines. Check the status next to the caller if it is unavailable.
- **Equalizer** adjusts the preamp and the type, frequency, gain and Q of each band. A low cut has no gain control.
- **Plugins** lists compatible LV2 and LADSPA audio effects. Type part of an effect name, select a result and click **Add**. Use **Scan** after installing new effects.

The processing order is noise suppression, gate, external plugins, compressor, EQ, normalization, limiter, then the caller’s final volume and mute. The result goes to Chat. Keep the Chat send to A2 off to exclude voices from your stream.

### Arrange and edit plugins

Drag plugins into order or use **Move up** and **Move down**. Uncheck a plugin to bypass it without losing its settings. **Remove** deletes that instance and its saved settings. Adding the same effect twice gives each copy independent controls.

Select an effect to change its parameters. Type a parameter name to filter the list, or change pages for effects with many controls. **Open editor** launches an available LV2 X11 editor in its own window. On Wayland this requires XWayland. You can keep using Audio Matrix controls if the editor does not open. Choosing another caller or another plugin closes the previous editor.

## Saved settings and recovery

Audio Matrix saves changes locally by permanent Fluxer user ID. A returning caller keeps their volume, mute, built-in effects, plugin order, parameter values and bypass choices, even after a username change. The caller’s row disappears when their stream closes. PipeWire tools can see the username and user ID while the stream is active.

If an effect is unavailable, the caller’s row shows a warning. Bypassing an effect keeps the caller’s saved mute and level in force. When the route to Chat or saved controls cannot be verified, the affected voice stays silent. Closing the mixer window leaves the audio service active.

Profiles are stored in `~/.config/LocalAudio/Fluxer/<userId>.json` or under the corresponding `XDG_CONFIG_HOME` directory. The panel refuses to replace an unreadable profile with defaults. If this happens, restore a known good copy and rejoin the call.
