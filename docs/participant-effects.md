# Effects on individual Fluxer voices

In the Fluxer caller controls, select a speaker to adjust their effects. The sound follows this order before Chat.

1. Noise suppression uses RNNoise or DeepFilterNet. DeepFilterNet needs the optional Linux x86-64 library. RNNoise handles missing or late frames. Each caller using DeepFilterNet has a separate denoiser process. It initializes both channels in sequence and returns them as a pair. If the denoiser stops, RNNoise covers both channels while Audio Matrix retries twice. The caller keeps the same route, mute, EQ and other effects. After repeated failures, Audio Matrix waits for a replacement library or for you to switch DeepFilterNet off and on again.
2. The gate reduces quiet background noise between words.
3. The plugins you add run in list order. Each entry has its own settings and bypass switch, even if you add the same effect twice.
4. Compression, EQ, loudness normalization and the limiter shape that caller’s signal.
5. Audio Matrix applies the caller’s final level and mute. The usual Chat controls still affect everyone on Chat.

Each processor works at 48 kHz. Normalization adds 5 ms of lookahead. Noise suppression and some plugins add more delay. To reduce CPU use, enable noise suppression only for speakers who need it. The microphone keeps its own noise suppression, EQ and speech detector.

When audio stops arriving, the DeepFilterNet workers for Voice Mic and individual callers sleep until a new 10 ms block arrives. The caller worker also checks every 50 ms that its denoiser process is still running. The audio callback queues each block without waiting for either worker.

## Installed effects

Choose **Scan** after installing a plugin. The picker supports LV2 and LADSPA audio effects with one or two inputs and the same number of outputs. It runs separate copies of a mono effect on left and right, with shared controls. It skips plugins that need unsupported host features, extra sidechain inputs or incompatible ports. Install plugins only from sources you trust. A separate process contains crashes but still has your user account’s file access.

Audio Matrix saves the chain, order, bypass flags and numeric input controls under the caller's user ID. Plugin-specific file selections, automation and non-numeric internal state are outside this profile. Use the same LV2 and LADSPA search paths in the desktop and user service.

**Open editor** launches a compatible LV2 X11 interface in a separate window. On Wayland, this needs Xwayland. Editing a numeric input in either window updates the same saved parameter. Meter and graph feedback requires a running effect and compatible LV2 ports. If the plugin window fails or cannot open, use Audio Matrix’s controls.

A missing effect or one producing non-finite samples is bypassed individually. If a caller’s processing worker crashes or hangs, Audio Matrix retries that caller without external effects and uses RNNoise when DeepFilterNet was selected. The saved settings are unchanged and the next call retries the original effects. Other callers use separate processes.

## Building and testing

The effects host uses the LV2 and RNNoise development files, Lilv, libX11, and Qt 6 Core. The AppImage includes the host tools and loads plugins installed on the machine. With `BUILD_TESTING=ON`, build `participant_dsp_test` and run `ctest --test-dir build --output-on-failure -R '^participant_dsp$'`. The test uses local LV2 and LADSPA fixtures and synthetic signals.

For a manual editor check, add **LSP Deesser Mono** to Alice only. Vary the threshold in Audio Matrix and check the threshold line in the plugin. Turn the plugin’s threshold knob, check that Audio Matrix updates and listen for changes to Alice alone. Check the spectrum and input/output meters while she speaks. Close the editor and verify that the effect keeps working. Rejoin and confirm that the same threshold returns.
