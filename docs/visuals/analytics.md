# Core Analytics

The seven displays read the selected visual mix. The 88 named presets and seven defaults include local interpretations of the controls in [BeamTracer’s Core Analytics catalog](https://beamtracer.com/docs/viz/visualizer-categories). Presets change the display only. Visual gain, sensitivity, normalization and combining sources all affect the meter readings.

## Spectrum Analyzer

Try **Stereo Ember** to compare left and right around the center. **Phosphor Deck** uses segmented LEDs, **Chrome Trace** draws a continuous line, and **Echo 3D** draws earlier spectra in perspective. Pick a frequency range inside 20 Hz to 20 kHz and choose a log, Mel, Bark or linear axis. Octave slicing sets the band count using the selected span. **Hold time** sets how long the peak markers stay up before gravity brings them down. Set it to zero to hide them.

## Oscilloscope and Oscilloscope Glow

- **Classic** adds center rulers to the grid. **Time** draws the waveform. **Spectrum** draws the frequency response. **Time + spectrum** puts the waveform above the spectrum.
- **Stereo X-Y** plots left against right. **Delay** plots the left channel against a delayed copy. **Tuned polar** wraps the selected waveform around a circle.
- In Oscilloscope, trigger mode looks for a zero crossing near the beginning of the buffer. **Auto** accepts either direction. **Stereo split** puts the left channel above the right.
- In Oscilloscope Glow, choose **Hue wave** for changing colors, **Wire echo** for stacked traces, or **Bass / mid / high** for three traces scaled by their respective band levels.

Both scopes keep eight recent frames for persistence. The time window covers up to 512 source samples, drawn with 512 points per channel. X-Y and Delay use 81 points and up to two recent frames. Spectrum trails combine both channels.

## Peak Meter and VU Meter

**Peak Meter** shows left and right sample peaks in dBFS. **Show peak** adds a white marker for each held peak. **Clip indicator** lights when the held value reaches approximately 0 dBFS. The readout shows two dashes below −99 dBFS. **VU Meter** maps the same peaks to two analog-style dials. **Reference level** places 0 VU and **Overshoot** reserves needle travel above it. **Show peak LED** lights at the reference level. The VU dials are a visual effect and do not implement calibrated analog meter ballistics.

The two meters hold each channel independently. With the default settings a peak stays at its maximum for 1.5 seconds, then falls by 24 dB each second until a louder sample takes over.

## Timeline and Spectrum

**Timeline** scrolls left. The scroll speed sets the visible window in seconds. The top lane tracks left peaks and the bottom lane tracks right peaks. Disable **Stereo mode** to see the combined level. Markers indicate one-second intervals. EQ colors respond to the relative channel peaks and the combined level.

**Spectrum** shows frequency from left to right and scrolls older measurements toward the top. Choose a waterfall, live contour, or both. The slowest speed shows about 4.2 seconds. Stereo split places the left channel above the right. Choose **Custom** to apply your tint to the waterfall.

The panel uses a 4,096-sample FFT plus an 8,192-sample FFT for low frequencies. It blends the two between 150 and 250 Hz and sends all selected bands per channel to the display. **Spectrum fidelity** controls the number of logarithmic bands, from 64 to 4096. The default is 512. Every setting maps directly to the FFT results. The time windows stay the same, so neighboring bands can share FFT information, particularly at low frequencies.

Analyzer peak markers sample the spectrum history. The analyzer fits bars to the available pixels and searches for peaks within each bar, sampling up to 32 frequencies for broad intervals.
