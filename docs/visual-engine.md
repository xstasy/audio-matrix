# Visualizer rendering

The Visualizer uses the Qt Quick scene graph inside a widget. Most visuals draw in one render pass before Qt composites the toolbar and side panels. [Gold Rivers](gold-rivers.md) also uses GPU compute passes to update currents and particles between frames. Qt's shader baker builds SPIR-V and desktop and ES GLSL variants from the same source. The panel checks for Vulkan on graphical desktops. On Wayland with Qt 6.4, the general Linux build defaults to OpenGL to keep fullscreen transitions stable. Set `QSG_RHI_BACKEND=opengl` before launching the panel to test the OpenGL path on newer Qt versions.

Install the Qt 6 Quick Widgets and Shader Tools development packages, including `qsb`, and Vulkan headers to build the panel. There are no runtime downloads. The AppImage uses the system graphics driver.

Gold Rivers sizes its elevation, shadow, particle and paint textures for the largest connected display when the scene opens. The default camera sees 70% of each axis. A 3840 × 2160 display uses a 5504 × 3096 field on a discrete GPU, giving the visible area about 3853 × 2167 samples at default zoom. This high setting uses about 1.52 GiB for the twelve half-float textures, including the two surfaces tracking displacement of both layers. Three additional camera targets use approximately 142 MiB at 4K. Integrated and software adapters have lower limits. A smaller allocation is retried if the first fails. Run `MATRIX_GOLD_NATIVE=1 build/src/panel/visuals/gold_rivers_test --benchmark` to check the visible texture coverage as well as the output size.

The canvas registers the scene as the root of its Quick widget. This keeps the scene and track labels attached when Qt replaces its internal window as the Visualizer joins the tab bar. The window test covers this startup sequence before the first audio source update.

## Shuffle transitions

During a crossfade, both visuals keep moving at their own speeds and respond to the current live mix. The outgoing visual keeps its own settings and history. Its opacity eases from full to zero over the incoming image, so the picture stays visible throughout the transition. Album covers and track labels appear once above both scenes.

Only the fade requires a second scene. The GPU blends the two at the canvas resolution without copying frames back to the CPU. Moving between the tab and a detached window transfers the elapsed time and visual state. Each window owns its own GPU resources. The outgoing scene is released when the fade ends.

The GPU test checks the blend at the midpoint, verifies removal of the outgoing scene and compares the final frame with a separate render of the incoming visual. To account for OpenGL rounding, fewer than 0.1% of pixels may differ by one step per 8-bit color channel.

## Catalog and effects

A category pairs an ordered JSON array with a GLSL scene function. Each entry supplies its name, base color, control ranges and defaults, and named looks. Optional text uses a locally drawn mask. The scene index follows the array order. User settings use visual names so changing the display order preserves them.

The shared shader inputs include elapsed animation time, the live waveform and stereo spectrum, level, bass, midrange, treble and beat. Sliders can follow level, bass, midrange, treble, beat or either channel peak at a signed depth. The renderer clamps the effective value within the control range without rewriting the saved setting.

Each channel reaches the shader at the full resolution of the analyzer. A single texture holds the two measured channels and a third value for motion and lighting. This third value emphasizes rises above each band's recent level over roughly 160 ms. A narrow peak also affects nearby pitches, falling to half strength about one semitone away. **Sensitivity** scales the response. The frequency plots, meters and scope traces use the measured signal directly.

Each visual maps frequencies to parts of its own scene. For example, notes light individual particles, deform rings and illuminate strands of a helix. The two strands in **Watson and Crick** follow the left and right channels independently. Test patterns and clock readouts retain their original function.

## Core Analytics

The Spectrum Analyzer offers linear and radial bars, LED segments, reflection and mirroring. Oscilloscope and Oscilloscope Glow draw the signal as a trace or glowing layers. Peak Meter and VU Meter show separate channel levels. The VU needles are a visual effect, not a calibrated meter. Timeline keeps a short rolling history of levels while open. Spectrum overlays the left and right frequency curves.

These are independent live implementations inspired by [BeamTracer’s visualizer reference](https://beamtracer.com/docs/viz/visualizer-categories). Presets are tuned locally. Their values and the controls available for each visual can differ from the reference.

## Checks

Run `ctest --test-dir build -R visual_ --output-on-failure` with testing enabled. The catalog test checks control ranges, preset round trips, audio modulation and shader resources. The GPU test renders a synthetic signal in each scene on a desktop and checks for blank frames. To inspect the results, create a directory and set `MATRIX_VISUAL_TEST_IMAGES` to its path before running `visual_engine_test --render`.

To check seams and sphere geometry against fresh frames, set `MATRIX_VISUAL_TEST_IMAGES` to an empty directory and run `ctest --test-dir build -j3 -R '^visual_(gpu|lines|spheres)$' --output-on-failure`. CTest waits for the GPU render to finish before either image comparison starts. These comparisons require Pillow.

## Clock masks

Digital faces use local time or the selected time zone. Display options include 24-hour, 12-hour, date and time until midnight. Flip Clock keeps the preceding and current glyphs in separate color channels, refreshing them when the displayed value changes. The analog clock receives the local wall time and fractional seconds directly.

## Matrix history and text

Waterfall keeps 128 full spectrum rows, updated 30 times a second. Pitch Stream stores the frequency and amplitude of the strongest band in the selected range for each row. Spectra Bars takes the maximum over every frequency in each bar. The top row is newest. The tab and pop-out share this texture data, as they do for Timeline. Scrolling Text expands `{TIME}`, `{DATE}` and `{WEEKDAY}` from the local clock.

Piano Fall uses the same spectrum history for trails. Background Discs delays the responses of successive rings and Spectra Bars uses it for peak decay. A fourth field in a preset can supply display text. DVD Screensaver also expands local clock tokens.

## Analysis controls

Each scene has room for 16 controls. An optional fifth entry on a control supplies the names for an integer selector starting at zero. Parameters beyond the end of an older preset use their default values. Peak and VU meters receive separate current and held amplitudes for each stereo channel. Hold time and decay are measured in milliseconds and dB per second. Timeline stores left peak, right peak and combined level for each column. Both spectrum displays can sample the recent spectrum history.

The spectrum texture stores separate left and right values and the larger of the two. Both oscilloscopes have eight rows of stereo waveform history at 60 Hz. Each row includes the spectrum at the same instant.

The catalog test checks all 14 shader families, with 206 visuals in the base build and 207 when Gold Rivers is enabled. To render the entire collection including every preset, run `MATRIX_VISUAL_ALL_PRESETS=1 build/src/panel/visuals/visual_engine_test --render`. This test uses a synthetic stereo signal. The nonblank check detects broken rendering, but it cannot measure resemblance to a reference.

Set `MATRIX_VISUAL_TEST_BANDS=4096` or another supported band count to run the same comparison at a different fidelity. The GPU test also changes fidelity on a live canvas and checks that the last frequency band and last waveform sample both survive.

The catalog excludes Visual Source, Title Cards, Arcade and game-themed presets. Pixel Cascade and Marble Madness retain their abstract tile and orbit effects. Dance Floor runs automatically without a rhythm game.

## High refresh rates

A single precise timer paces the selected scene. With matching Qt 6.10–6.12 Quick Widgets private development headers, each pending frame is queued for the next event loop turn. This avoids a second coalescing delay on high refresh displays. Rebuild after Qt upgrades when using private headers. Other builds keep Qt’s standard widget scheduling. On capable hardware, enable `MATRIX_VISUAL_CHECK_TIMING=1` with the GPU test to compare actual render callbacks to a 240 Hz timer without forcing framebuffer readbacks.
