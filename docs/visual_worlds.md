# Visualizer scene guide

The scenes below use local GPU shaders and the selected live audio. Their controls
and preset values are tuned for Audio Matrix. They are independent designs based
on the [visualizer catalog](https://beamtracer.com/docs/viz/visualizer-categories).
They do not require a browser, downloaded models or a camera.

## Organic

- **Biojelly** shows a single bright bell with two distant companions. Bass
  contracts the bell, mids light its rim and highs light the trailing filaments.
  Both Biojelly and Pelagia can cover the surface with editable characters
  or tint bands by intensity. Kanji rendering depends on installed fonts.
- **Medusae** shows a top view. Change the lobe count and ribbon curl to
  separate the pulsing central shape from the fringe.
- **Birds** moves a flock over mountain silhouettes. Treble scatters the birds.
  **Fish Impressions** alternates between a shoal and a fish outline. Raise
  Shape hold to make the outline more distinct. In Word Play, type a short
  word to change the formation. The fish remain in motion.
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
  width and a crosswind. **Smoke Simulation** has five named emitters. Choose a
  centered plume, a ring, frequency bars, a wandering plume or a pair of
  plumes. Bass pressure widens them as the low frequencies grow stronger.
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

## Space

- **Binary System** links two orbiting suns with a bright stream. **Binary Star**
  traces their orbit in particles. Change Separation and Orbit tilt to see
  both objects pass through conjunction.
- **Galaxy** projects a rotating spiral of gas and stardust. **Protostar** puts
  two jets over a disk. **Supernova** builds an expanding shell and **Big Bang
  Theory** sends light out across the whole field.
- **Planetesimal** follows a belt of rocks. **Planetary Accretion** follows a
  forming planet. **Planetoidal Life** wraps orbits around one world. Choose
  Tendrils under Visualization to turn the rings into a braid suspended in space.
  **Solar System** shows eight planets. The sizes and distances are illustrative.
- **Singularity** bends a disk behind a dark sphere. **Super Black Hole**
  twists the disk face on. **Wrinkle In Time** warps a grid, **Warp Tunnel**
  stretches stars into streaks, and **Wormhole** twists a luminous tube.
- **Data Globe** animates paths with live audio. **Audio Earth** maps
  frequency bands to an atmospheric halo. Ice coverage changes the polar caps. Both use stylized continents and
  procedural lights. No map, location or traffic data is fetched.

## Creative

- **Dance Floor** choreographs jointed silhouettes under lights. **Lemmings**
  renders an abstract crowd and **Ready Player One** shows a retro audio
  console. These are passive animations with no game characters or scoring.
  **Intergalactic** moves a small robot through a field of stars, and **Sky
  Toasters** animates winged appliances.
- **Piano Fall** lights keys as their frequencies sound. Harmonics can light
  several keys together. Bars show the last few seconds of signal history.
  In the default falling view the newest sound enters at the top. Set Trail
  direction to Rise to see trails rise from the keys instead.
- **Radial Atlas** plots live bands in polar, ring, petal, spiral, chord
  and radar layouts. Adjust Paper to put colored ink on a light background.
  **Data Flow** switches between flowing packets, frequency columns, heat maps
  and cells with an editable headline. In both visuals the chart uses the
  current signal. A Calendar layout groups bands into rows of seven.
- **Audioreactive Logo** and **DVD Screensaver** animate editable text.
  Choose Clock Bounce in DVD Screensaver to display the local time.
  **Post Impressionist** paints a shifting coastal landscape. These designs
  use local drawing and text in place of uploaded logos, images and lyrics.
- **Crystal Bundles**, **Silicon City**, **Pillarfall** and **Liquid Voxels**
  arrange signals as mirrored trails, blocks, glass capsules and waves.
  **Laser Show** draws fans on a reflective stage. **Electric Waves** and
  **Angular CRT** combine generated curves with live waveform samples.
- **Manifold Machine**, **Prismatic Tetrahedra**, **The Bit** and **Poly Sonic**
  use rotating geometric forms. **Reflection Tree** branches recursively.
  **Mandelbrot** exposes the center and iteration limit. High magnification
  may place the entire frame inside the dark region. Choose Default to return.
  In Julia Morphing, the initial coordinate shifts with each pixel and the
  fractal constant drifts slowly. Orbit trap reveals filaments by highlighting
  points that approach a moving ring during iteration.
- **Audio Torus** maps bands along a wire surface. **Torus Displacement** uses a
  rippling solid surface. **Geometric Tunnel** moves through shifting panels,
  and **Rorschach Test** folds a flowing field into mirrored ink.

## Backgrounds

- **Flight of the Navigator** flies a chrome glider over clouds. Raise Ocean
  for more reflections. Lower Glider scale to zero to see just the landscape.
- **Ring of Fire** wraps turbulence around a glowing core. **Event Horizon**
  has a dark center, and **Background Reactor** turns segmented rings in
  opposite directions.
- **Background Discs** maps live frequencies around circles. Ring lag sets the
  delay in milliseconds between adjacent rings. Choose zero to make them
  respond together. Ripple adds a travelling wave. **Dot Matrix** combines
  radial pulses with luminous folds that respond to waveform samples.
  Compare Club Pulse for stronger rings with Ember Fold for a pure wake.
- **Glitter** layers tumbling flecks. **Geometric Cave** projects a tunnel
  of facets. **Background Cylinders** moves a wave through a field of caps.
  **Cubic Debris** tumbles blocks through three layers.
- **Volumetric Light** draws rays through a haze. **Background Liquid**
  refracts moving stripes through a folded surface.
