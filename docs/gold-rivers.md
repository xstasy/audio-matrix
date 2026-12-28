# Gold Rivers

Open **Visualizer → Simulation → Gold Rivers**. Watch the central rock as you play a track with a strong beat. A low current can split around the rock while a cloud higher in the oil crosses it.

In **Settings → Liquid paint**, choose **Gold · Copper · Silver**, **Teal · Violet · Gold**, **Ruby · Sapphire · Emerald** or **Deep gold · Champagne**. Click any of the three swatches to change that pigment. The currents keep moving as the colors change. **Save as…** remembers the three colors with your scene.

Each drop enters through one of the three paint feeds. Paint spreads into a dense layer near the rock and a translucent layer higher in the oil. Each layer carries its own mix of pigments with the current at its depth. A rising current lifts paint off the bottom. Settling returns it to the valley. Fine metallic flakes turn in the current and glint under the same light.

## Shape the scene

| Controls | What to watch |
| --- | --- |
| Terrain seed, New terrain, Zoom | Generate a landscape locally with one click, enter a seed to revisit a valley, or zoom in. Changing the seed starts a fresh flow. |
| Current, Tilt, Turbulence | Adjust the flow along the channel, across the slope and through smaller eddies. |
| Whirlpool, Updraft | Pull pigment into a descending spiral or lift it into a rising column. |
| Rain, Burst, Settling | Balance the fine shower, denser drops on musical hits and the rate at which particles sink. |
| Light direction, Light elevation, Shadows | Move the light around the relief. A low light casts longer shadows behind ridges. |
| Sparkle, Metallic sheen, Particle size, Refraction | Change how the grains catch the light and how the relief looks through the oil. |

Choose **Save as…** to store a personal preset with the terrain seed and controls. The preset stores the settings. It does not record the exact positions of the moving particles.

## Rendering and availability

This prototype uses a three-dimensional velocity grid to carry individual particles through the oil. The grid and terrain have their own resolutions, independent of the output size. The shadow pass traces rays across the generated elevation map and caches the result. This works without dedicated hardware ray tracing. It models direct shadows from the terrain, with separate shading for the pigment and glass.

Gold Rivers requires Qt 6.7 or newer, matching Qt Gui private development headers at build time and a graphics backend with compute shader support at runtime. The build uses Qt Shader Tools to bundle the shaders. The rest of the visualizer still builds with Qt 6.4. The general build without the required headers omits Gold Rivers.

## Reproduce a motion check

For a live preview driven only by **Media**, run the following commands. The window uses temporary settings and keeps your mixer, routes and saved visualizer preferences intact. It reports aggregate levels and frame counts. Close the window to end the preview, or add `--seconds 15` for a timed run.

```sh
cmake --build build --target gold_rivers_media
build/gold_rivers_media --palette 4
```

Both preview and capture accept `--palette 1` through `--palette 4` in the order above. With testing enabled and a graphical session available, run the following commands from the repository root.

```sh
cmake --build build --target gold_rivers_test
ctest --test-dir build --output-on-failure -R '^gold_rivers$'
```

The test drives the real visualizer canvas with synthetic audio and leaves the live audio graph alone. It compares two runs with the same seed and timestamps. Both start silent, then only one receives a beat. It also checks for a nonblank image, continued motion in silence and a visible difference when shadows are switched off and on. It reports a skip if the display or compute backend is unavailable. A rendering failure during the test counts as a failure.

At 1.3 seconds the test holds the clock still, transfers the running scene to a second window and back, then widens the view to 32∶9 and restores its original size. It checks for terrain detail on both edges of the wide view. After each transfer and the round trip through the wide view, at least 99.9% of the pixels must match the original within two levels per color channel. Finally, it checks that changing the terrain seed visibly changes the image.

To inspect an eight-second sequence, choose an empty output directory. The default capture advances 480 steps at 60 steps per second and saves every second frame. Play the numbered PNGs at 30 fps. The last 1.5 seconds have silent input. The capture logs the framebuffer size, allows for rounding at high display scales and fails if the resolution changes during the sequence.

```sh
build/src/panel/visuals/gold_rivers_test --capture /tmp/gold-rivers --width 1920 --height 1080 --frames 480 --stride 2
```

To compare the cost of steady playback with shadows off and on, run the benchmark separately.

```sh
build/src/panel/visuals/gold_rivers_test --benchmark
```

The benchmark requests 3840 × 2160 pixels and verifies the framebuffer dimensions with a single readback before timing begins. After 60 warmup frames per setting, it times 180 Qt render intervals per setting without taking screenshots. These figures describe widget rendering. They exclude the initial terrain and shadow setup and do not measure the compositor’s final display rate.
