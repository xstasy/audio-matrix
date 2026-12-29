# Gold Rivers

Open **Visualizer → Simulation → Gold Rivers**. With **Landscape** set to **Auto by terrain seed**, each new terrain picks a different scene. Choose a specific scene to keep its style of motion as you explore new terrain seeds. **Relief** scales the height of the bed. Set it to 0 for a completely flat surface or increase it up to 1.5 for steeper slopes.

| Preview option | Landscape | Motion |
| --- | --- | --- |
| `--landscape 1` | Winding channel | Pigment follows the valley and settles in fine streaks along the banks. |
| `--landscape 2` | Flat oil sheet | Broad layers slide past each other over a shallow bed. Light grains drift slowly across the surface. |
| `--landscape 3` | Branching delta | Two faster currents meet. Heavier particles come to rest along smaller tributaries. |
| `--landscape 4` | Suspended gold | A rising current folds clouds of flakes through dark oil. Larger flakes lag behind the lighter ones as they turn. |

Open **Settings → Liquid paint** to choose a palette. Try the fifth palette to watch a pale pearl stream work its way between two copper-red banks.

| Preview option | Palette | Effect |
| --- | --- | --- |
| `--palette 1` | Gold · Copper · Silver | Warm gold and copper with silver highlights. This is the default. |
| `--palette 2` | Teal · Violet · Gold | Cool ribbons with a warm gold accent. |
| `--palette 3` | Ruby · Sapphire · Emerald | Three saturated colors make the separate feeds easy to follow. |
| `--palette 4` | Deep gold · Champagne | Subtle transitions between bronze, gold and pale champagne. |
| `--palette 5` | Garnet · Copper · Pearl | A pearl stream runs through garnet and copper pigment. |
| `--palette 6` | Malachite · Jade · Pearl | A milky jade wash with deposits of gold. |

Click a swatch to change one pigment. Turn **Marbling** up to bring out the feathered edges of a stream and the fine striations in the surrounding paint. Turn it down to see individual particle deposits on the underlying rock. It starts at 0.78 on a scale from 0 to 1. You can adjust the colors and marbling as the currents move. **Save as…** remembers all three colors and the marbling setting with your scene.

Each drop enters through one of the three paint feeds. Paint spreads into a dense layer near the rock and a translucent layer higher in the oil. Each layer carries its own mix of pigments with the current at its depth. A rising current lifts paint off the bottom. Settling returns it to the valley. Fine metallic flakes turn in the current and glint under the same light.

## Macro lens

Under **Settings → Macro lens**, **Focus distance** moves the sharp plane from the glass at 0 to the deepest riverbed at 1. The starting value of 0.78 favors the flowing lower paint. Move toward 0 for a falling drop. Raise **Aperture** for a shallower depth of field, or set it to 0 for a fully sharp view. Its starting value is 0.58. Both controls are saved with the scene.

Use **Camera travel** to glide along the channel. The camera turns back inside the simulated area. Set travel to 0 for a stationary overhead view. At very wide fields of view, travel decreases to keep the edges covered.

The camera samples the lower paint and suspended plumes separately at the output resolution. Each reflective flake spreads into a disk according to its own depth. Adjusting focus or aperture leaves the currents and deposits intact.

## Vortex placement

**Automatic** places the whirlpool and updraft along the seeded river. Switch to **Manual** to move each one independently. X is measured left to right and Y runs from the top to the bottom of the whole simulated area. Both range from 0 to 1. Changing the zoom or moving the camera leaves the two centers anchored to the landscape. Scene presets include manual positions.

## Shape the scene

| Controls | What to watch |
| --- | --- |
| Terrain seed, New terrain, Zoom | Gold Rivers generates a fresh landscape each time you open it. To keep one landscape, enter a seed, save the scene or choose a preset. Turn **New terrain on open** back on to resume automatic generation. Fullscreen and detached windows share the same current. |
| Current, Tilt, Turbulence | Adjust the flow along the channel, across the slope and through smaller eddies. |
| Whirlpool, Updraft | Pull pigment into a descending spiral or lift it into a rising column. |
| Rain, Burst, Settling | Balance the fine shower, denser drops on musical hits and the rate at which particles sink. |
| Light direction, Light elevation, Shadows | Move the light around the relief. A low light casts longer shadows behind ridges. |
| Sparkle, Metallic sheen, Particle size, Refraction | Change how the grains catch the light and how the relief looks through the oil. |

Turn off **Default music reactions** to stop the built-in boosts to flow and turbulence. The **∿** button beside each adjustable force still lets you choose a signal and set how strongly it affects that force.

**Drop trigger** works independently. Sudden rises in the selected signal release a burst of paint. It starts on **Beat**. Try **Bass** for drops on low notes, or choose **Off** to keep only the steady rain. **Sensitivity** applies to both the trigger and your custom controls.

Choose **Save as…** to store a personal preset with the terrain seed and controls. The preset stores the settings. It does not record the exact positions of the moving particles.

### Terrain bookmarks

In Gold Rivers settings, choose **Bookmark…** below **Terrain seed** to save the current landscape by name. Choose a name from **Terrain bookmarks** to recall its terrain seed, landscape and relief while retaining the current paint, lens, camera and force settings. Recalling a bookmark turns off **New terrain on open** so the landscape stays selected.

Use **Remove** to forget the selected bookmark. This leaves the current terrain and any saved scene presets intact. Use **Save as…** near the top of settings to save a complete scene.

## Rendering and availability

This prototype uses a 256 × 144 × 28 velocity grid to carry 786,432 particles through the oil. The velocity grid drives the broad currents. Finer eddies stretch the paint between grid cells. The terrain, light and two persistent paint layers are sized for the display when the scene opens. On a discrete GPU at 4K, the default view uses about one terrain sample per screen pixel. Zooming in magnifies these samples. Smaller GPUs can use a lower resolution. The shadow pass traces rays across the generated elevation map and caches the result. This works without dedicated hardware ray tracing. It models direct shadows from the terrain, with separate shading for the pigment and glass.

Gold Rivers requires Qt 6.7 or newer, matching Qt Gui private development headers at build time and a graphics backend with compute shader support at runtime. The build uses Qt Shader Tools to bundle the shaders. The rest of the visualizer still builds with Qt 6.4. The general build without the required headers omits Gold Rivers.

## Reproduce a motion check

For a live preview driven only by **Media**, run the following commands. The window uses temporary settings and keeps your mixer, routes and saved visualizer preferences intact. Add `--fullscreen` to open the same fullscreen view as F11. Press Escape to return. The preview reports aggregate levels, frame counts, the active graphics backend, canvas size, renderer output size and terrain resolution. At native 4K, check for `canvas=3840x2160` and `output=3840x2160` together. Close the window to end the preview, or add `--seconds 15` for a timed run.

```sh
cmake --build build --target gold_rivers_media
build/gold_rivers_media --landscape 1 --palette 5
```

Both preview and capture accept the landscape and palette options above. The capture tool also accepts a specific seed from 0 to 999 with `--seed`. To check motion with synthetic audio, enable testing and run the following commands from the repository root in a graphical session.

```sh
cmake --build build --target gold_rivers_test
ctest --test-dir build --output-on-failure -R '^gold_rivers$'
```

The test drives the real visualizer canvas with synthetic audio and leaves the live audio graph alone. It compares two runs with the same seed and timestamps. Both start silent, then only one receives a beat. It also checks for a nonblank image, continued motion in silence and a visible difference when shadows are switched off and on. It reports a skip if the display or compute backend is unavailable. A rendering failure during the test counts as a failure.

At 1.3 seconds the test holds the clock still, transfers the running scene to a second window and back, then widens the view to 32∶9 and restores its original size. It checks for terrain detail on both edges of the wide view. After each transfer and the round trip through the wide view, at least 99.9% of the pixels must match the original within two levels per color channel. It checks that changing the terrain seed visibly changes the image, then verifies distinct frames and active motion in all four landscapes.

To inspect an eight-second sequence, choose an empty output directory. The default capture advances 480 steps at 60 steps per second and saves every second frame. Play the numbered PNGs at 30 fps. The last 1.5 seconds have silent input. The capture logs the framebuffer size, allows for rounding at high display scales and fails if the resolution changes during the sequence.

```sh
build/src/panel/visuals/gold_rivers_test --capture /tmp/gold-rivers --palette 5 --width 3840 --height 2160 --frames 480 --stride 2
```

The small **Offline capture** window counts the frames being saved. Each frame uses the requested resolution. Saving PNGs can take much longer than playing the scene. Use the Media preview to judge live motion.

For a focus comparison, add `--focus 0.78 --aperture 0.58` to the capture command. Repeat with `--aperture 0` in another directory. The motion check compares the same instant at both focus extremes with the aperture closed and fully open.

To compare the cost of steady playback with shadows off and on, run the benchmark separately.

```sh
build/src/panel/visuals/gold_rivers_test --benchmark
```

The benchmark requests 3840 × 2160 pixels and verifies the framebuffer dimensions with a single readback before timing begins. After 60 warmup frames per setting, it times 180 Qt render intervals per setting without taking screenshots. These figures describe widget rendering. They exclude the initial terrain and shadow setup and do not measure the compositor’s final display rate.
