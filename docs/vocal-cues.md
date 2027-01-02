# Vocal Cues

The bottom of Settings shows which model is processing audio, even while the sound list scrolls. A dimmed slider keeps its last value until you enable that sound again.

To install **ONNX INT8** and **ONNX FP16**, choose either one in Settings and click **Download**. One 18.8 MiB transfer installs both models and the Linux x64 CPU runtime for the mic and all callers. Closing the window leaves the transfer running. **Cancel** stops it for all voices. The files work offline after installation. A failed check leaves any previous installation in place. Click **Retry** to try again.

The panel verifies the [runtime archive](https://github.com/microsoft/onnxruntime/releases/tag/v1.32.0), [streaming models](https://huggingface.co/Lumonopolis/vocal-cues/tree/2f3e4fdd4921593e64946ae9ff274cd5a8046afc) and extracted files before publishing them under `$XDG_DATA_HOME/audio-matrix/vocal-cues` (normally `~/.local/share/audio-matrix/vocal-cues`). Allow 60 MiB of free space for staging a first install.

**Native Q8** and **Native Q4** work offline from the first launch. Each optional ONNX detector uses the same local audio features and the same suppression rules. The processor keeps the current detector running while another loads. With no previous detector it uses Q8. If an optional model fails verification or inference, Settings reports the active fallback.

Each voice has its own detector, levels and timing. Vocal Cues lowers the whole voice when a selected event is detected. It cannot separate two sounds recorded together. When several sounds coincide the strongest selected reduction wins. **Protect speech** leaves overlapping speech alone. **Reduce slightly** halves the reduction in dB, capped at 6 dB even for Mute. **Apply normal suppression** also reduces the words. Mute reaches silence in 2 ms. The level recovers in up to 5 ms.

**Mute** silences the parts of a sound the model detects. For isolated coughs and throat clearing, the filter uses a more sensitive threshold and holds the selected level across gaps of up to 100 ms. The hold ends early when speech is likely. This adds no playback delay. A missed sound or its first few milliseconds can still be audible.

**Low latency** adds no playback buffer. The detector needs 20 ms of input and 40 ms of future audio. The start of a cough can get through, and a late result can soften the following word. **Buffered** holds 80 ms of audio, or adds 60 ms when a background filter already buffers at least 20 ms. This includes a scheduling margin. DeepFilterNet, voice gates, other effects, devices and network transport can add their own delay. All apps using that voice receive the delayed sound.

Audio Matrix measures the installed RNNoise delay to align buffered suppression with the right part of the voice. With a 30 ms RNNoise delay, the 60 ms Vocal Cues buffer brings the combined delay to 90 ms. Fluxer callers and Chat outputs also clear the full denoiser delay when audio resumes after mute.

Analysis runs locally on a mono copy of the original audio. Missed buffered decisions leave that frame alone. Stopping the stream clears its timing history. Stereo channels share one gain after dynamics. Existing gates can still close on quiet or non-speech audio.
