# Audio for Visualizer

Select Aux and Media to drive one visual with both channels. Their audio stays on its existing routes. A channel reflects what enters that bus. Choosing A0 or A1 instead follows everything reaching that output, including its individual sends and effects. Selecting both a channel and the output carrying it can count that sound twice.

## Levels

- **Follow mixer** uses the selected sources’ faders. This is the default.
- **Normalize sources** automatically balances quieter and louder inputs before combining them. A shared gain preserves each source’s stereo balance. Quiet gaps do not increase the boost.
- **Independent visual gain** lets each source contribute from −60 to +36 dB of visual gain. If Aux plays 12 dB quieter in your headphones, its visual level stays steady. On A0, this mode ignores the A0 fader. It still reflects changes to Aux and other channels feeding A0.

In all three modes, mute and the bottom stop on a fader remove that source. The remaining sources keep driving the visual. A missing or reserved device contributes nothing. The visualizer never switches to a different device automatically.

## Voice Mic

Choosing Mic activates processed Voice Mic even when no call is open. The visualizer uses the same processed signal as a recording app, so a limiter can still reduce boosted peaks. Muting Voice Mic clears its contribution. The internal visualizer stream alone does not trigger the Mixer’s warning for speaking on mute.

Deselect Mic or hide the last visualizer view to release this capture. A detached visual stays active when the main panel is hidden. Other apps and pinned meters keep their normal behavior.

## How the panel handles samples

The panel reads short buffers of 48 kHz audio from the existing monitors. It mirrors mono Voice Mic to both sides and uses the Mixer’s stereo downmix on surround buses. Each input retains at most 207 ms of recent samples in memory. The panel aligns their recent samples by arrival time and sample count. This is approximate across different hardware clocks. It never delays playback.

The Mixer already accounts for whether a monitor includes device volume. Independent mode reverses the common nonzero fader gain from that result. Visual gain changes apply only to the analyzer. The visual receives a stereo waveform, two logarithmic spectra covering 20 Hz to 20 kHz, levels for three frequency bands and a short pulse for detected attacks. Beat detection follows the live signal and has no knowledge of future notes.

## Beat timing

The visualizer also estimates tempo and beat position from recurring attacks in the selected mix. It compares intervals from 60 to 200 BPM, checks for missing beats and favors recent hits. Timing follows the audio samples. Changing the display resolution or frame rate leaves it intact.

The tempo detector averages energy over 50 ms so the oscillations of a sustained bass note do not look like a drum pattern. The separate Beat control keeps its short response time.

A lone attack can trigger the Beat control immediately. The tempo estimate takes at least four attacks and loses confidence when the rhythm disappears. It checks intervals between the 10 ms block boundaries to avoid rounding faster rhythms to half speed. Sparse music, syncopation and equal subdivisions can still produce ambiguous estimates.

## Frequency ranges

Frequency mappings read the stronger channel in each FFT bin before the spectrum display groups frequencies or holds peaks. The analyzer shares its existing transforms. Increasing Spectrum fidelity changes the graph without moving the frequencies used by the mappings.

Adjacent measurements are about 5.9 Hz apart below 246 Hz and 11.7 Hz apart above. Very narrow ranges can share a bin. Each mapping controls its own release once the sound leaves the analysis window.

## Verification

After building the tests, run `ctest --test-dir build -R '^visual_audio' --output-on-failure`. Unit tests exercise waveform alignment, spectra, mute, silent gaps, gain modes and beat response. The playback integration test feeds two separate tones through private PipeWire sinks with different monitor volume behavior. When the voice plugin is available, the microphone test uses a speech fixture and checks activation, release, mute and detection of a separate recording app.

Changing the input set, muting a selected channel or hiding the last visual clears the rolling history and held peaks. Detaching or returning to the tab with the same sources keeps them.

The source button shows Voice Mic first whenever it is selected. In a narrow window, **Mic + 2** means Mic and two additional sources. Hover over it to see the full list.
