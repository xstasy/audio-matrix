# Visualizer preferences

The first session starts on Aux. A shared mix follows you as you change visuals. Enable **Override for this visual** to start with a copy of the shared mix and edit it separately. Disable the override to use the current shared mix again.

The panel saves your last visual, tweaks, custom presets, pin choices, audio sources, level mode and independent gains under `LocalAudio/Visualizer`. An override is keyed by visual name. Playback channels keep their IDs across renames. Opening a saved mix after restarting the panel never activates Voice Mic. If the saved mix only contained Mic, reselect it explicitly.

If your last visual is missing from this version, Visualizer opens Galaxy. Saved presets and audio preferences for unavailable visuals stay on disk. The favorites list shows only available visuals and preserves their order.

Star a visual to add it to the end of your favorites at the top of the list. Drag favorites to reorder them. When you filter the list, only matching favorites change places. The tab and detached window share the same order, which the panel saves between sessions. Removing a star keeps the visual’s presets and audio preferences.

Press **Up** for the previous visual or **Down** for the next one on your keyboard or controller D-pad without opening the Visuals panel. Each press moves one step through the full list, starting with your favorites and wrapping at either end. The browser keeps your search and category filters for the next time you open it.

Keep the **Visualizer** tab selected and focus the Audio Matrix window or the detached visual, including fullscreen. Switching tabs disables these shortcuts even if the detached picture keeps playing. Lists, text fields and settings controls keep their usual keys. Click the picture to return focus to it.

On Linux, connect a gamepad before or during playback. Audio Matrix detects D-pads exposed as a hat axis or separate Up and Down buttons. It needs read access to the controller through your desktop session. The app opens the device without taking exclusive control and releases it when you leave the tab or switch apps.

Star at least two visuals and enable **Shuffle** to cycle through your favorites. Each round visits the favorites in random order, with no immediate repeats between rounds. Adding or removing a star changes the next draw. Dragging favorites preserves the current round.

Shuffle starts off. By default, each visual plays for 30 seconds before a 5-second crossfade. In Visualizer Settings, set **Interval** from 5 to 3,600 seconds and **Fade time** from 1 to 15 seconds. The next interval starts when the fade finishes. The panel remembers these settings between sessions.

The incoming visual uses its saved settings and audio mix. Choosing a visual manually starts a fresh interval. Switching away from a docked visual pauses shuffle, while a visible detached window keeps playing. Turn shuffle off to let the current fade finish and stay on that visual.

Rendering and capture for the picture pause when you switch away from the docked tab, minimize the visualizer or hide it in the tray. They also pause when the desktop reports that the window is no longer exposed. Some desktops don't report fully covered windows or inactive workspaces. A partially visible or unfocused picture keeps its normal frame rate.

Hiding the mixer leaves a visible detached picture running on any monitor. Hiding the last picture keeps playback, pinned meters and the [audio and analysis feeds for other applications](visual-socket.md) running.

Choose **Spectrum fidelity** under **Frame rate** in Visualizer Settings. The choices are 64, 128, 256, **512** (default), 1024, 2048 and 4096 bands per channel. Lower settings group more frequencies together. Higher settings preserve finer detail, especially in the treble, and use more processing power. Try **Waterfall** or **Spectrum Analyzer** to see the difference. The choice takes effect immediately and follows you across visuals, windows and restarts. It leaves the audio mix, fader meters and frame rate unchanged.

**Now playing** defaults to **Flying + cover** and applies to all visuals. The cover turns gently from side to side and tilts forward and back, with a soft reflection that follows the turn. It lifts slightly on each beat alongside the artist and title. The cover and both lines grow with the visible picture, including in a maximized tab or fullscreen. The text sits directly over the visual and stays clear of the artwork and toolbar. Choose **Flying text** for the same motion without loading artwork, **Static + cover** to keep both the cover and lettering still or **Off** to hide the overlay.

Click **Now playing** in the bottom center toolbar (**♫** in narrow windows) to hide the artists, titles and album covers in both corners together. Click again to restore your last style, even after restarting Audio Matrix. This setting is shared across the tab, detached window and fullscreen. It leaves your audio mix unchanged.

While the picture is visible, Audio Matrix matches playing MPRIS sessions to audio streams using process IDs, application names and stream titles. A physical output includes the buses sent to it. If the same player reaches the mix twice, it appears once. A player without a clear match can stay hidden, for example when two browser tabs share one audio process on different routes.

Up to two tracks appear, one in each bottom corner. Cover images can come from a local file, an embedded image or a direct public HTTPS link supplied by the player. A music note replaces missing or unsupported covers. The panel keeps artwork in memory. Turning the display off or hiding the last visual closes the player monitor and clears the overlay.

Changing the style of an editable text visual keeps your message. Presets with their own content, such as Clock Wall, replace the text. Personal presets restore the text you saved. **Reset** restores the original message and controls.

The shared frame rate defaults to **Follow Settings**. It tracks Meter performance live. High follows the screen showing the visual, Very High requests twice that rate (up to 1,000 Hz) and Ultra requests 1,000 updates per second. With [Display override](guide.md#mixer-meters-themes-and-hdr-indicators) enabled, **Follow Settings** and **Match display** use the entered rate for every meter preset. Fixed Visualizer targets, including **Custom…** (10–1,000 FPS), stay independent. These targets can exceed what a screen or graphics card can deliver. Preset changes and resets leave the frame rate preference alone.

With two displays connected, run `MATRIX_VISUAL_CHECK_OUTPUT=1 build/visualizer_test` to check monitor selection and compare the active High target with each window’s actual screen. The test counts rendered frames during each half-second sample and checks the menu resolution against the fullscreen framebuffer on each display. Run this check on a desktop that exposes the current output modes and supports native rendering. On Wayland, the menu uses the compositor’s named output modes when built with wayland-client 1.20 or later.
