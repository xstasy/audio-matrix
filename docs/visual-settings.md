# Visualizer preferences

The first session starts on Aux. A shared mix follows you as you change visuals. Enable **Override for this visual** to start with a copy of the shared mix and edit it separately. Disable the override to use the current shared mix again.

The panel saves your last visual, tweaks, custom presets, pin choices, audio sources, level mode and independent gains under `LocalAudio/Visualizer`. An override is keyed by visual name. Playback channels keep their IDs across renames. Opening a saved mix after restarting the panel never activates Voice Mic. If the saved mix only contained Mic, reselect it explicitly.

Star a visual to add it to the end of your favorites at the top of the list. Drag favorites to reorder them. When you filter the list, only matching favorites change places. The tab and detached window share the same order, which the panel saves between sessions. Removing a star keeps the visual’s presets and audio preferences.

**Now playing** defaults to **Cards + titles** and applies to all visuals. Choose **Flying titles** to see the artist and title move through any visual without loading artwork. Two tracks fly in separate lanes. **Corner cards** keeps the artwork and text in place.

While the picture is visible, Audio Matrix matches playing MPRIS sessions to audio streams using process IDs, application names and stream titles. A physical output includes the buses sent to it. If the same player reaches the mix twice, it appears once. A player without a clear match can stay hidden, for example when two browser tabs share one audio process on different routes.

The cards show up to two tracks. Cover images can come from a local file, an embedded image or a direct public HTTPS link supplied by the player. A music note replaces missing or unsupported covers. The panel keeps artwork in memory. Turning the display off or hiding the last visual closes the player monitor and clears the cards.

Changing the style of an editable text visual keeps your message. Presets with their own content, such as Clock Wall, replace the text. Personal presets restore the text you saved. **Reset** restores the original message and controls.

The shared frame rate defaults to **Follow Settings**. It tracks Meter performance live. High follows the screen showing the visual, Very High requests twice that rate and Ultra requests 1,000 updates per second. The custom target range is 10–1,000 FPS. These targets can exceed what a screen or graphics card can deliver. Preset changes and resets leave the frame rate preference alone.

With two displays connected, run `MATRIX_VISUAL_CHECK_OUTPUT=1 build/visualizer_test` to check monitor selection and compare the active High target with each window’s actual screen. The test reports render counts during each half-second sample.
