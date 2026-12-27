# Visualizer scene guide

The scenes below use local GPU shaders and the selected live audio. Their controls
and preset values are tuned for Audio Matrix. They are independent designs based
on the [visualizer catalog](https://beamtracer.com/docs/viz/visualizer-categories).
They do not require a browser, downloaded models or a camera.

## Organic

- **Biojelly** shows a single bright bell with two distant companions. Bass
  contracts the bell, mids light its rim and highs light the trailing filaments.
- **Medusae** shows a top view. Change the lobe count and ribbon curl to
  separate the pulsing central shape from the fringe.
- **Birds** moves a flock over mountain silhouettes. Treble scatters the birds.
  **Fish Impressions** alternates between a shoal and a fish outline. Raise
  Shape hold to make the outline more distinct.
- **Pelagia** spreads small jellies across several depths. **Jellyfish** shows a
  side view of the colony with longer arms. The schools use moving cells, so
  the GPU can draw a dense field without tracking thousands of individual bodies.
- **T-Rex** animates a fossil in profile. Jaw opening follows loudness and
  bass lifts the skeleton as it strides.

For a quick check, switch between the **Crimson** and **Moon Jelly** presets
in Biojelly with music playing, then change to Birds and compare its sky and
movement. Run `python3 -B tests/visual_worlds.py` to check preset ranges, mode
order and shader compilation.

## Simulation

- **Explosions** cycles through ignition and smoke. **Fireball** sustains the
  core. **Fire Simulation** places a flame along the lower edge. Try a narrow
  width and a crosswind. **Smoke Simulation** follows the drift of a plume.
- **Plasma Disk** draws a flat spiral discharge. **Plasma Ball** adds curved
  reflections, a glowing electrode and a branching corona.
- **Water Ball** refracts light through a moving surface. **Water Floor** shows
  ripples in perspective and **Knick Knack** adds a small island.
- **Lava Lamp** merges blobs as they pass. **Splish Splash** launches droplets
  on arcs whose duration changes with gravity.
- **Fluid Simulation** and **Fluid and Particles** shear a dye field in alternating
  directions. Raise Vorticity to pull the dye into thin ribbons.

The shader computes each frame from time and current audio, so changing the
window size preserves motion. The fluid effects approximate flow without
storing or simulating the previous frame. Explosions uses a repeating cycle,
with bass and beat accents on the fire.
