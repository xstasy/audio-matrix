# Vocal Cues

**Native Q8** and **Native Q4** work offline from the first launch. Each optional ONNX detector uses the same local audio features and the same suppression rules. The processor keeps the current detector running while another loads. With no previous detector it uses Q8. If an optional model fails verification or inference, Settings reports the active fallback.

Each voice has its own detector, levels and timing. Vocal Cues lowers the whole voice when a selected event is detected. It cannot separate two sounds recorded together. When several sounds coincide the strongest selected reduction wins. **Protect speech** leaves overlapping speech alone. **Reduce slightly** halves the reduction in dB, capped at 6 dB even for Mute. **Apply normal suppression** also reduces the words. Mute reaches silence in 2 ms. The level recovers in up to 5 ms.

**Low latency** adds no playback buffer. The detector needs 20 ms of input and 40 ms of future audio. The start of a cough can get through, and a late result can soften the following word. **Buffered** holds 80 ms of audio, or adds 60 ms when a background filter already buffers at least 20 ms. This includes a scheduling margin. DeepFilterNet, voice gates, other effects, devices and network transport can add their own delay. All apps using that voice receive the delayed sound.

Analysis runs locally on a mono copy of the original audio. Missed buffered decisions leave that frame alone. Stopping the stream clears its timing history. Stereo channels share one gain after dynamics. Existing gates can still close on quiet or non-speech audio.
