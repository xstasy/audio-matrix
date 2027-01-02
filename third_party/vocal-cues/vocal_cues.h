/*
 * vocal_cues.h — Freestanding ISO C99 streaming inference kernel for vocal-cues v0.2.0.
 *
 * Compiles with zero external dependencies (zero libc/libm on WASM, strict ISO C99
 * -std=c99 -pedantic -Wall -Wextra -Werror, MSVC cl.exe compatible) to:
 *   - Browser / Edge WASM-SIMD128 (<= 35 KiB, zero imports, AudioWorklet + Cloudflare workerd)
 *   - Native ARM64 NEON+DotProd / x86-64 AVX2 / portable ISO C99 shared library & CPython wheel
 *
 * Supports .vcbin v3 (Q8_0, FP16) and .vcbin v4 (Q4_0 mixed-width + Q8 stem + Q4 ring cache).
 *
 * Apache-2.0 — Lumonopolis / vocal-cues
 */

#ifndef VOCAL_CUES_H
#define VOCAL_CUES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__wasm__)
#define VC_API
#define VC_WASM_API __attribute__((visibility("default")))
#elif defined(_WIN32)
#define VC_API __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define VC_API __attribute__((visibility("default")))
#else
#define VC_API
#endif

#define VC_SAMPLE_RATE 16000
#define VC_CHUNK_SAMPLES 320
#define VC_N_MELS 80
#define VC_CHANNELS 208
#define VC_HIDDEN 520
#define VC_GRU_HIDDEN 224
#define VC_GRU_LAYERS 2
#define VC_N_BLOCKS 5
#define VC_N_CLASSES 10
#define VC_LOOKAHEAD 2
#define VC_RING_TOTAL_FRAMES 124 /* 4*(1+2+4+8+16) */

#define VC_DTYPE_Q8_0 1
#define VC_DTYPE_FP16 2
#define VC_DTYPE_Q4_0 3

#define VC_V4_F32_POOL 20480
#define VC_V4_SC_POOL 14336

/* Class indices 0..9 (0..6 backward-compatible with v0.1.x) */
enum {
    VC_CLS_LAUGHTER = 0,
    VC_CLS_SIGH = 1,
    VC_CLS_COUGH = 2,
    VC_CLS_THROAT_CLEARING = 3,
    VC_CLS_SNEEZE = 4,
    VC_CLS_SNIFF = 5,
    VC_CLS_BREATHING = 6,
    VC_CLS_MUSIC_SINGING = 7,
    VC_CLS_CRYING_SOBBING = 8,
    VC_CLS_NON_SPEECH_ALERT = 9
};

typedef struct {
    const void *q;        /* int8* (Q8), uint16* (FP16), or packed 8-row u4 nibbles (Q4) */
    const float *sc;      /* float* [out_dim] per-row scale (Q8/Q4), NULL for FP16 */
    const float *row_sum; /* float* [out_dim] row_sum (Q8) or per-row min (Q4), NULL for FP16 */
    int out_dim;
    int in_dim;
    int in_pad;
    uint8_t dtype;
} vc_mat_t;

typedef struct {
    uint32_t version;
    uint32_t dtype;
    uint32_t flags;
    uint32_t mel_nz;
    uint32_t total_bytes;
    int block_hidden[VC_N_BLOCKS];

    /* Frontend tables (zero-copy views into .vcbin buffer) */
    const float *hann;
    const float *fft_cos;
    const float *fft_sin;
    const uint16_t *fft_bitrev;
    const uint16_t *mel_start;
    const uint16_t *mel_end;
    const float *mel_packed;

    /* Stem (v3: FP32 conv2/conv3; v4: INT8 SDOT conv2/conv3) */
    const float *conv1_w, *conv1_b, *gn1_w, *gn1_b;
    const float *conv2_w, *conv2_b, *gn2_w, *gn2_b;
    const int8_t *conv2_q;
    const float *conv2_sc;
    const float *conv3_w, *conv3_b, *gn3_w, *gn3_b;
    const int8_t *conv3_q;
    const float *conv3_sc;
    vc_mat_t proj_w;
    const float *proj_b, *stem_ln_w, *stem_ln_b;

    /* 5 CausalConvNeXt blocks (pwconv2 pre-fused with gamma) */
    const float *dw_w[VC_N_BLOCKS];
    const float *dw_b[VC_N_BLOCKS];
    const float *blk_ln_w[VC_N_BLOCKS];
    const float *blk_ln_b[VC_N_BLOCKS];
    vc_mat_t pw1_w[VC_N_BLOCKS];
    const float *pw1_b[VC_N_BLOCKS];
    vc_mat_t pw2_w[VC_N_BLOCKS];
    const float *pw2_b[VC_N_BLOCKS];

    /* 2-layer UniGRU */
    vc_mat_t gru_ih[VC_GRU_LAYERS];
    vc_mat_t gru_hh[VC_GRU_LAYERS];
    const float *gru_bih[VC_GRU_LAYERS];
    const float *gru_bhh[VC_GRU_LAYERS];

    /* Output norm + heads */
    const float *out_ln_w, *out_ln_b;
    const float *cue_w, *cue_b;
    const float *aux_w, *aux_b;

    /* Static unpacked FP32 tables for v4 compact FP16 non-matrix & row scales (0 heap allocs) */
    float v4_f32[VC_V4_F32_POOL];
    float v4_sc[VC_V4_SC_POOL];
} vc_weights_t;

typedef struct {
    float vad_threshold;
    float speech_confirm_threshold;
    float speech_override_threshold;
    uint32_t suppress_mask;
    uint32_t speech_override_mask;
    float class_thresholds[VC_N_CLASSES];
    uint8_t class_hangover[VC_N_CLASSES];
    uint8_t idle_reset_frames;
} vc_gate_config_t;

typedef struct {
    int32_t allow_barge_in;
    int32_t suppressing_class; /* -1 = none, 0..9 = class idx, 10 = non_speech */
    float suppressing_prob;
    float speech_prob;
    float cue_probs[VC_N_CLASSES];
    float effective_probs[VC_N_CLASSES];
} vc_gate_result_t;

/* Opaque per-call streaming state (allocated cleanly by caller using vc_stream_size). */
typedef struct vc_stream vc_stream_t;

/* Exact byte size of vc_weights_t for FFI callers (Python ctypes, Rust, Go). */
VC_API size_t vc_weights_size(void);

/* Initialize zero-copy weights view from a 4-byte-aligned .vcbin buffer (64-byte recommended). Returns 0 on success. */
VC_API int vc_weights_init(vc_weights_t *w, const void *buf, size_t len);

/* Fill cfg with the locked v0.2.0 validation-calibrated barge-in defaults. */
VC_API void vc_gate_config_default(vc_gate_config_t *cfg);

/* Exact byte size required for one vc_stream_t instance (~17.6 KiB Q4, ~31.6 KiB Q8, ~53.4 KiB FP16). */
VC_API size_t vc_stream_size(const vc_weights_t *w);

/* Initialize a caller-allocated vc_stream_t (must be >= vc_stream_size(w) bytes, 16-byte aligned). */
VC_API int vc_stream_init(vc_stream_t *s, const vc_weights_t *w, const vc_gate_config_t *cfg);

/* Reset all mutable per-call state (Mel, ring caches, GRU hidden state, hangover gate). */
VC_API void vc_stream_reset(vc_stream_t *s);

/* Configure one-shot post-cue idle reset threshold in 20 ms frames (default 25 = 0.5 s, 0 disables). */
VC_API void vc_stream_set_idle_reset(vc_stream_t *s, int idle_reset_frames);

/* Step one 20 ms (320-sample @ 16 kHz) PCM chunk -> 10 cue probabilities + speech_present probability. */
VC_API void vc_stream_step_pcm(
    vc_stream_t *s,
    const float *pcm320,
    float *cue_probs10,
    float *speech_prob_out
);

/* Step directly from two precomputed 10 ms Log-Mel frames (160 floats, [2, 80]). */
VC_API void vc_stream_step_mel(
    vc_stream_t *s,
    const float *mel160,
    float *cue_probs10,
    float *speech_prob_out
);

/* Flush final 2 bounded-lookahead (40 ms) frames at end of stream. */
VC_API void vc_stream_flush(
    vc_stream_t *s,
    float *cue_probs_2x10,
    float *speech_probs_2
);

/* Step one 20 ms PCM chunk and evaluate the companion barge-in gate against vad_prob in one call. */
VC_API void vc_stream_step_gate(
    vc_stream_t *s,
    const float *pcm320,
    float vad_prob,
    vc_gate_result_t *out
);

/* Extract causal 80-bin Log-Mel for one 320-sample chunk into mel_out[160] (for parity testing). */
VC_API void vc_stream_extract_mel(
    vc_stream_t *s,
    const float *pcm320,
    float *mel_out160
);

#ifdef __cplusplus
}
#endif

#endif /* VOCAL_CUES_H */
