# Lines visuals

Choose a visual, then try a preset and adjust its controls while audio plays. The artwork and preset values are original interpretations of the [BeamTracer catalog](https://beamtracer.com/docs/viz/visualizer-categories). The controls below describe the local effects.

| Visual | What to try |
| --- | --- |
| Chevron Flow | Raise bend to turn the moving louvers into chevrons. |
| Vortex Tunnel | Increase split for a burst of separate color channels on the beat. The strands stay continuous around the funnel as its center moves. |
| Flow Lines | Spread the ribbons and watch their reflection ripple below. |
| Ridge Lines | Lower height for a contour map or increase it for a ridgeline. |
| Beam Wall | Widen the center gap to walk between two banks of light. |
| Lissajous | Try a simple frequency ratio, then shift the phase to open the knot. |
| Line Dance | Increase twist and watch the star curl into a rotor. |
| Concentric Rings | Open a larger aperture and adjust the gaps between rings. |
| Resonate | Change the spacing to loosen or tighten the glowing spring. |
| Nexus Lattice | Adjust the reflection independently of the grid. |
| Line Morph | Raise lobe depth to pull a clover from the shifting shell. |
| Line Weave | Use a multiplier of two to trace a cardioid with straight chords. |
| Linear Chaos | Adjust scale to expose smaller contours in the moving field. |
| Linear Music | Bend the spectrum until its two ends meet in a circle. |
| Node Nebula | Increase clusters to connect more satellites to each hub. |
| Lumin Thread | Compare a single bright trace with a fan of echoes. |

To check angular seams across Lines, Particles and Winamp Tribute, render the engine test frames and run `tests/visual_lines.py` with `MATRIX_VISUAL_TEST_IMAGES` set to their directory. The optional image test uses Pillow and checks the color changes across neighboring rows.
