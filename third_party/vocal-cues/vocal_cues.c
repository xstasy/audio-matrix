/*
 * vocal_cues.c — Freestanding ISO C99 streaming inference kernel for vocal-cues v0.2.0.
 *
 * Zero external runtime dependencies (no libc/libm on WASM, zero ORT/PyTorch everywhere,
 * strict ISO C99 -std=c99 -pedantic -Wall -Wextra -Werror, MSVC cl.exe compatible).
 * Supports:
 *   - .vcbin v4 VC_DTYPE_Q4_0 (~858 KiB weights, ~17.6 KiB/stream): 8-row Q4 SDOT/AVX2/WASM + Q8 stem + Q4 ring
 *   - .vcbin v3 VC_DTYPE_Q8_0 (~1.98 MiB weights, ~31.6 KiB/stream): 4-row Q8 SDOT/AVX2/WASM + Q8 ring
 *   - .vcbin v3 VC_DTYPE_FP16 (~3.58 MiB weights, ~53.4 KiB/stream): <=1e-3 max diff vs FP32 ONNX
 *
 * Apache-2.0 — Lumonopolis / vocal-cues
 */

#include "vocal_cues.h"

#if !defined(VC_FORCE_SCALAR)
#if defined(__aarch64__) || defined(_M_ARM64)
#define VC_USE_NEON 1
#include <arm_neon.h>
#if defined(__ARM_FEATURE_DOTPROD)
#define VC_USE_DOTPROD 1
#endif
#if defined(__ARM_FEATURE_FP16_VECTOR_ARITHMETIC)
#define VC_USE_FP16_NEON 1
#endif
#endif
#if defined(__wasm_simd128__)
#define VC_USE_WASM_SIMD 1
#include <wasm_simd128.h>
#endif
#if defined(__AVX2__)
#define VC_USE_AVX2 1
#include <immintrin.h>
#elif defined(__F16C__) || defined(__FMA__) || defined(__SSE__) || defined(_M_X64) || defined(_M_AMD64) || (defined(_M_IX86_FP) && (_M_IX86_FP >= 1))
#include <immintrin.h>
#endif
#if defined(__F16C__)
#define VC_USE_F16C 1
#endif
#if defined(__SSE__) || defined(_M_X64) || defined(_M_AMD64) || (defined(_M_IX86_FP) && (_M_IX86_FP >= 1))
#define VC_USE_SSE 1
#endif
#endif /* !VC_FORCE_SCALAR */

#if defined(_MSC_VER)
#define VC_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define VC_NOINLINE __attribute__((noinline))
#else
#define VC_NOINLINE
#endif

/* --- Freestanding memory helpers --- */

static void vc_zero(void *dst, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) p[i] = 0;
}

static void vc_copy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
}

#if defined(__wasm__)
void *memset(void *dst, int c, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    for (size_t i = 0; i < n; i++) p[i] = v;
    return dst;
}
void *memcpy(void *dst, const void *src, size_t n) {
    vc_copy(dst, src, n);
    return dst;
}
#endif

/* --- Freestanding IEEE-754 math (<2e-7 accuracy, zero libm, zero non-ISO builtins) --- */

static inline uint32_t vc_f32_bits(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return v.u;
}

static inline float vc_bits_f32(uint32_t u) {
    union { float f; uint32_t u; } v;
    v.u = u;
    return v.f;
}

static inline float vc_sqrtf(float x) {
    if (!(x > 0.0f)) return 0.0f;
#if defined(VC_USE_NEON)
    return vget_lane_f32(vsqrt_f32(vdup_n_f32(x)), 0);
#elif defined(VC_USE_SSE)
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
#elif defined(VC_USE_WASM_SIMD)
    return wasm_f32x4_extract_lane(wasm_f32x4_sqrt(wasm_f32x4_splat(x)), 0);
#else
    /* Strict ISO C99 IEEE-754 sqrt (<= 0.5 ULP across full normalized FP32 range) */
    uint32_t u = vc_f32_bits(x);
    float y = vc_bits_f32(0x1FBD1DF5u + (u >> 1));
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    return y;
#endif
}

static inline float vc_fabsf(float x) {
    return vc_bits_f32(vc_f32_bits(x) & 0x7FFFFFFFu);
}

static inline float vc_expf(float x) {
    if (x <= -87.3365f) return 0.0f;
    if (x >= 88.0f) x = 88.0f;
    float t = x * 1.4426950408889634f;
    int32_t k = (int32_t)(t >= 0.0f ? (t + 0.5f) : (t - 0.5f));
    float kf = (float)k;
    float r = (x - kf * 0.693359375f) + kf * 0.000212194440f;
    float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.16666667f +
              r * (0.041666668f + r * (0.008333334f + r * 0.0013888889f)))));
    uint32_t scale_bits = (uint32_t)(k + 127) << 23;
    return p * vc_bits_f32(scale_bits);
}

#if !defined(VC_USE_NEON)
static inline float vc_logf(float x) {
    if (x <= 1e-38f) return -87.49823f;
    uint32_t bits = vc_f32_bits(x);
    int32_t e = (int32_t)((bits >> 23) & 0xFFu) - 127;
    float m = vc_bits_f32((bits & 0x007FFFFFu) | 0x3F800000u);
    if (m > 1.41421356f) {
        m *= 0.5f;
        e += 1;
    }
    float y = (m - 1.0f) / (m + 1.0f);
    float y2 = y * y;
    float ln_m = 2.0f * y * (1.0f + y2 * (0.333333343f + y2 * (0.200000003f +
                 y2 * (0.142857149f + y2 * 0.111111112f))));
    return ln_m + (float)e * 0.69314718056f;
}
#endif

static inline float vc_sigmoidf(float x) {
    if (x < -30.0f) x = -30.0f;
    if (x > 30.0f) x = 30.0f;
    return 1.0f / (1.0f + vc_expf(-x));
}

#if !defined(VC_USE_NEON) && !defined(VC_USE_WASM_SIMD)
static inline float vc_tanhf(float x) {
    if (x > 10.0f) return 1.0f;
    if (x < -10.0f) return -1.0f;
    float ax = vc_fabsf(x);
    float e2 = vc_expf(-2.0f * ax);
    float r = (1.0f - e2) / (1.0f + e2);
    return x < 0.0f ? -r : r;
}
#endif

static inline float vc_geluf(float x) {
    float v = x * (-1.59576912f - 0.071354816f * x * x);
    return x / (1.0f + vc_expf(v));
}

#if defined(VC_USE_NEON)
static inline float32x4_t vc_rcp_f32x4(float32x4_t y) {
    float32x4_t r = vrecpeq_f32(y);
    r = vmulq_f32(vrecpsq_f32(y, r), r);
    r = vmulq_f32(vrecpsq_f32(y, r), r);
    return r;
}

static inline float32x4_t vc_exp4_f32x4(float32x4_t x) {
    x = vmaxq_f32(vminq_f32(x, vdupq_n_f32(88.0f)), vdupq_n_f32(-87.0f));
    int32x4_t k = vcvtnq_s32_f32(vmulq_f32(x, vdupq_n_f32(1.4426950408889634f)));
    float32x4_t kf = vcvtq_f32_s32(k);
    float32x4_t r = vfmaq_f32(x, kf, vdupq_n_f32(-0.69314718056f));
    float32x4_t p = vfmaq_f32(vdupq_n_f32(0.16666667f), vdupq_n_f32(0.041666668f), r);
    p = vfmaq_f32(vdupq_n_f32(0.5f), p, r);
    p = vfmaq_f32(vdupq_n_f32(1.0f), p, r);
    p = vfmaq_f32(vdupq_n_f32(1.0f), p, r);
    float32x4_t sc = vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(k, vdupq_n_s32(127)), 23));
    return vmulq_f32(p, sc);
}

static inline float32x4_t vc_log_f32x4(float32x4_t x) {
    x = vmaxq_f32(x, vdupq_n_f32(1e-38f));
    uint32x4_t bits = vreinterpretq_u32_f32(x);
    int32x4_t e = vsubq_s32(vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(bits, 23), vdupq_n_u32(0xFFu))), vdupq_n_s32(127));
    float32x4_t m = vreinterpretq_f32_u32(vorrq_u32(vandq_u32(bits, vdupq_n_u32(0x007FFFFFu)), vdupq_n_u32(0x3F800000u)));
    uint32x4_t gt = vcgtq_f32(m, vdupq_n_f32(1.41421356f));
    m = vbslq_f32(gt, vmulq_f32(m, vdupq_n_f32(0.5f)), m);
    e = vaddq_s32(e, vreinterpretq_s32_u32(vandq_u32(gt, vdupq_n_u32(1u))));
    float32x4_t c1 = vdupq_n_f32(1.0f);
    float32x4_t y = vmulq_f32(vsubq_f32(m, c1), vc_rcp_f32x4(vaddq_f32(m, c1)));
    float32x4_t y2 = vmulq_f32(y, y);
    float32x4_t poly = vfmaq_f32(vdupq_n_f32(0.142857149f), vdupq_n_f32(0.111111112f), y2);
    poly = vfmaq_f32(vdupq_n_f32(0.200000003f), poly, y2);
    poly = vfmaq_f32(vdupq_n_f32(0.333333343f), poly, y2);
    poly = vfmaq_f32(c1, poly, y2);
    float32x4_t ln_m = vmulq_f32(vmulq_f32(vdupq_n_f32(2.0f), y), poly);
    return vfmaq_f32(ln_m, vcvtq_f32_s32(e), vdupq_n_f32(0.69314718056f));
}
#elif defined(VC_USE_WASM_SIMD)
static inline v128_t vc_exp_f32x4(v128_t x) {
    x = wasm_f32x4_max(wasm_f32x4_min(x, wasm_f32x4_splat(88.0f)), wasm_f32x4_splat(-87.0f));
    v128_t k = wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(wasm_f32x4_mul(x, wasm_f32x4_splat(1.4426950408889634f))));
    v128_t kf = wasm_f32x4_convert_i32x4(k);
    v128_t r = wasm_f32x4_add(wasm_f32x4_sub(x, wasm_f32x4_mul(kf, wasm_f32x4_splat(0.693359375f))),
                              wasm_f32x4_mul(kf, wasm_f32x4_splat(0.000212194440f)));
    v128_t p = wasm_f32x4_add(wasm_f32x4_splat(0.008333334f), wasm_f32x4_mul(wasm_f32x4_splat(0.0013888889f), r));
    p = wasm_f32x4_add(wasm_f32x4_splat(0.041666668f), wasm_f32x4_mul(p, r));
    p = wasm_f32x4_add(wasm_f32x4_splat(0.16666667f), wasm_f32x4_mul(p, r));
    p = wasm_f32x4_add(wasm_f32x4_splat(0.5f), wasm_f32x4_mul(p, r));
    p = wasm_f32x4_add(wasm_f32x4_splat(1.0f), wasm_f32x4_mul(p, r));
    p = wasm_f32x4_add(wasm_f32x4_splat(1.0f), wasm_f32x4_mul(p, r));
    v128_t sc = wasm_i32x4_shl(wasm_i32x4_add(k, wasm_i32x4_splat(127)), 23);
    return wasm_f32x4_mul(p, sc);
}
#endif

/* 4x-unrolled 4-wide SIMD GELU (NEON sigmoid-cubic <5e-4; WASM/scalar exact A&S 7.1.26) */
static VC_NOINLINE void vc_gelu_vec(float *x, int n) {
    int i = 0;
#if defined(VC_USE_NEON)
    const float32x4_t c_one = vdupq_n_f32(1.0f);
    const float32x4_t c_a = vdupq_n_f32(-1.59576912f);
    const float32x4_t c_b = vdupq_n_f32(-0.071354816f);

#define VC_GELU4_NEON(xv, outv) do { \
    float32x4_t vv = vmulq_f32((xv), vfmaq_f32(c_a, c_b, vmulq_f32((xv), (xv)))); \
    float32x4_t dd = vaddq_f32(c_one, vc_exp4_f32x4(vv)); \
    float32x4_t rr = vrecpeq_f32(dd); \
    rr = vmulq_f32(vrecpsq_f32(dd, rr), rr); \
    (outv) = vmulq_f32((xv), rr); \
} while (0)

    for (; i + 15 < n; i += 16) {
        float32x4_t x0 = vld1q_f32(x + i + 0), x1 = vld1q_f32(x + i + 4);
        float32x4_t x2 = vld1q_f32(x + i + 8), x3 = vld1q_f32(x + i + 12);
        float32x4_t y0, y1, y2, y3;
        VC_GELU4_NEON(x0, y0); VC_GELU4_NEON(x1, y1);
        VC_GELU4_NEON(x2, y2); VC_GELU4_NEON(x3, y3);
        vst1q_f32(x + i + 0,  y0); vst1q_f32(x + i + 4,  y1);
        vst1q_f32(x + i + 8,  y2); vst1q_f32(x + i + 12, y3);
    }
    for (; i + 3 < n; i += 4) {
        float32x4_t x0 = vld1q_f32(x + i), y0;
        VC_GELU4_NEON(x0, y0);
        vst1q_f32(x + i, y0);
    }
#undef VC_GELU4_NEON
#elif defined(VC_USE_WASM_SIMD)
    const v128_t c_one = wasm_f32x4_splat(1.0f);
    const v128_t c_a = wasm_f32x4_splat(-1.59576912f);
    const v128_t c_b = wasm_f32x4_splat(-0.071354816f);

    for (; i + 3 < n; i += 4) {
        v128_t xv = wasm_v128_load(x + i);
        v128_t vv = wasm_f32x4_mul(xv, wasm_f32x4_add(c_a, wasm_f32x4_mul(c_b, wasm_f32x4_mul(xv, xv))));
        v128_t y = wasm_f32x4_div(xv, wasm_f32x4_add(c_one, vc_exp_f32x4(vv)));
        wasm_v128_store(x + i, y);
    }
#endif
    for (; i < n; i++) x[i] = vc_geluf(x[i]);
}

static inline float vc_f16_to_f32(uint16_t h) {
#if defined(VC_USE_FP16_NEON)
    return vgetq_lane_f32(vcvt_f32_f16(vreinterpret_f16_u16(vdup_n_u16(h))), 0);
#elif defined(VC_USE_F16C)
    return _cvtsh_ss(h);
#else
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    if (exp == 0) {
        if (mant == 0) return vc_bits_f32(sign);
        while ((mant & 0x0400u) == 0) {
            mant <<= 1;
            exp--;
        }
        exp++;
        mant &= ~0x0400u;
    } else if (exp == 31) {
        return vc_bits_f32(sign | 0x7F800000u | (mant << 13));
    }
    return vc_bits_f32(sign | ((exp + 112u) << 23) | (mant << 13));
#endif
}

static inline uint16_t vc_f32_to_f16(float f) {
    if (!(f == f)) return 0;
    if (f > 65504.0f) f = 65504.0f;
    if (f < -65504.0f) f = -65504.0f;
#if defined(VC_USE_FP16_NEON)
    return vget_lane_u16(vreinterpret_u16_f16(vcvt_f16_f32(vdupq_n_f32(f))), 0);
#elif defined(VC_USE_F16C)
    return (uint16_t)_cvtss_sh(f, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
#else
    uint32_t x = vc_f32_bits(f);
    uint16_t sign = (uint16_t)((x >> 16) & 0x8000u);
    int32_t exp = (int32_t)((x >> 23) & 0xFFu) - 127 + 15;
    uint32_t mant = x & 0x007FFFFFu;
    if (exp <= 0) {
        if (exp < -10) return sign;
        mant |= 0x00800000u;
        uint32_t shift = (uint32_t)(14 - exp);
        return (uint16_t)(sign + ((mant + (1u << (shift - 1))) >> shift));
    }
    if (exp >= 31) return (uint16_t)(sign | 0x7BFFu);
    uint32_t r = ((uint32_t)exp << 10) + ((mant + 0x1000u) >> 13);
    if (r >= 0x7C00u) r = 0x7BFFu;
    return (uint16_t)(sign | r);
#endif
}

/* --- Weights parser (.vcbin v3 & v4 zero-copy + static FP16 unpack pools) --- */

static inline int vc_align64_checked(size_t *off, size_t len) {
    size_t rem = *off & 63u;
    if (rem) {
        size_t add = 64u - rem;
        if (add > len - *off) return -1;
        *off += add;
    }
    return 0;
}

static int vc_read_f32(const uint8_t *base, size_t len, size_t *off, size_t count, const float **out) {
    if (*off > len || count > (len - *off) / sizeof(float)) return -1;
    *out = (const float *)(base + *off);
    *off += count * sizeof(float);
    return 0;
}

static int vc_read_u16(const uint8_t *base, size_t len, size_t *off, size_t count, const uint16_t **out) {
    if (*off > len || count > (len - *off) / sizeof(uint16_t)) return -1;
    *out = (const uint16_t *)(base + *off);
    *off += count * sizeof(uint16_t);
    return 0;
}

static int vc_read_i8(const uint8_t *base, size_t len, size_t *off, size_t count, const int8_t **out) {
    if (*off > len || count > len - *off) return -1;
    *out = (const int8_t *)(base + *off);
    *off += count;
    return 0;
}

static int vc_read_f16_pool(
    const uint8_t *base, size_t len, size_t *off, size_t count,
    float *pool, size_t *pool_used, size_t pool_cap, const float **out
) {
    if (*off > len || count > (len - *off) / sizeof(uint16_t)) return -1;
    if (count > pool_cap - *pool_used) return -2;
    const uint16_t *src = (const uint16_t *)(base + *off);
    float *dst = pool + *pool_used;
    for (size_t i = 0; i < count; i++) dst[i] = vc_f16_to_f32(src[i]);
    *off += count * sizeof(uint16_t);
    *pool_used += count;
    *out = dst;
    return 0;
}

static int vc_read_mat_v3(
    const uint8_t *base, size_t len, size_t *off,
    int out_dim, int in_dim, uint32_t dtype, vc_mat_t *m
) {
    m->out_dim = out_dim;
    m->in_dim = in_dim;
    m->dtype = (uint8_t)dtype;
    if (dtype == VC_DTYPE_Q8_0) {
        int in_pad = ((in_dim + 31) / 32) * 32;
        m->in_pad = in_pad;
        if (vc_align64_checked(off, len)) return -1;
        size_t q_bytes = (size_t)out_dim * (size_t)in_pad;
        if (q_bytes > len - *off) return -1;
        m->q = base + *off;
        *off += q_bytes;
        if (vc_align64_checked(off, len)) return -1;
        size_t s_bytes = (size_t)out_dim * sizeof(float);
        if (s_bytes > len - *off) return -1;
        m->sc = (const float *)(base + *off);
        *off += s_bytes;
        if (vc_align64_checked(off, len)) return -1;
        if (s_bytes > len - *off) return -1;
        m->row_sum = (const float *)(base + *off);
        *off += s_bytes;
        return 0;
    } else if (dtype == VC_DTYPE_FP16) {
        m->in_pad = in_dim;
        m->sc = NULL;
        m->row_sum = NULL;
        if (vc_align64_checked(off, len)) return -1;
        size_t h_bytes = (size_t)out_dim * (size_t)in_dim * sizeof(uint16_t);
        if (h_bytes > len - *off) return -1;
        m->q = base + *off;
        *off += h_bytes;
        return 0;
    }
    return -2;
}

static int vc_read_mat_v4_q4(
    const uint8_t *base, size_t len, size_t *off,
    int out_dim, int in_dim,
    float *sc_pool, size_t *sc_used, size_t sc_cap,
    vc_mat_t *m
) {
    if ((out_dim & 7) != 0 || (in_dim & 15) != 0 || out_dim <= 0 || in_dim <= 0) return -3;
    m->out_dim = out_dim;
    m->in_dim = in_dim;
    m->in_pad = in_dim;
    m->dtype = VC_DTYPE_Q4_0;
    if (vc_align64_checked(off, len)) return -1;
    size_t q_bytes = ((size_t)out_dim * (size_t)in_dim) >> 1;
    if (q_bytes > len - *off) return -1;
    m->q = base + *off;
    *off += q_bytes;
    if (vc_align64_checked(off, len)) return -1;
    if (vc_read_f16_pool(base, len, off, (size_t)out_dim, sc_pool, sc_used, sc_cap, &m->sc)) return -1;
    if (vc_align64_checked(off, len)) return -1;
    if (vc_read_f16_pool(base, len, off, (size_t)out_dim, sc_pool, sc_used, sc_cap, &m->row_sum)) return -1;
    return 0;
}

static int vc_read_mat_v4_q8(
    const uint8_t *base, size_t len, size_t *off,
    int out_dim, int in_dim, vc_mat_t *m
) {
    return vc_read_mat_v3(base, len, off, out_dim, in_dim, VC_DTYPE_Q8_0, m);
}

VC_API size_t vc_weights_size(void) {
    return sizeof(vc_weights_t);
}

VC_API int vc_weights_init(vc_weights_t *w, const void *buf, size_t len) {
    if (!w || !buf || len < 64) return -1;
    if (((uintptr_t)buf & 3u) != 0u) return -7;
    const uint8_t *base = (const uint8_t *)buf;
    if (base[0] != 'V' || base[1] != 'C' || base[2] != '0' || base[3] != '2') return -2;

    uint32_t hdr[16];
    vc_copy(hdr, base, 64);
    const uint32_t ver = hdr[1];
    if (ver != 3u && ver != 4u) return -3;
    if (ver == 3u && hdr[2] != VC_DTYPE_Q8_0 && hdr[2] != VC_DTYPE_FP16) return -4;
    if (ver == 4u && hdr[2] != VC_DTYPE_Q4_0) return -4;
    if (ver == 3u && (hdr[3] != 0u || hdr[14] != 0u || hdr[15] != 0u)) return -4;
    if (ver == 4u && ((hdr[3] & ~31u) != 0u || (hdr[3] & 6u) != 6u || (hdr[15] & ~0xFFu) != 0u)) return -4;
    if (hdr[4] != VC_CHANNELS || hdr[6] != VC_GRU_HIDDEN ||
        hdr[7] != VC_GRU_LAYERS || hdr[8] != VC_N_BLOCKS || hdr[9] != VC_LOOKAHEAD ||
        hdr[10] != VC_N_CLASSES || hdr[11] != 2u) {
        return -5;
    }
    if (ver == 3u && hdr[5] != VC_HIDDEN) return -5;
    if (ver == 4u && (hdr[5] < 16u || hdr[5] > VC_HIDDEN || (hdr[5] & 15u) != 0u)) return -5;
    if (len < (size_t)hdr[13]) return -6;

    vc_zero(w, sizeof(*w));
    w->version = ver;
    w->dtype = hdr[2];
    w->flags = hdr[3];
    w->mel_nz = hdr[12];
    w->total_bytes = hdr[13];

    if (ver == 3u) {
        for (int bi = 0; bi < VC_N_BLOCKS; bi++) w->block_hidden[bi] = VC_HIDDEN;
    } else {
        uint32_t p03 = hdr[14];
        uint32_t p4 = hdr[15];
        int max_h = 0;
        for (int bi = 0; bi < VC_N_BLOCKS; bi++) {
            uint32_t code = (bi < 4) ? ((p03 >> (bi * 8)) & 0xFFu) : (p4 & 0xFFu);
            int h = (int)(code * 8u);
            if (h < 16 || h > VC_HIDDEN || (h & 15) != 0) return -8;
            w->block_hidden[bi] = h;
            if (h > max_h) max_h = h;
        }
        if ((uint32_t)max_h != hdr[5]) return -9;
    }

    size_t off = 64;
    if (vc_read_f32(base, len, &off, 400, &w->hann)) return -10;
    if (vc_read_f32(base, len, &off, 256, &w->fft_cos)) return -10;
    if (vc_read_f32(base, len, &off, 256, &w->fft_sin)) return -10;
    if (vc_read_u16(base, len, &off, 512, &w->fft_bitrev)) return -10;
    if (vc_read_u16(base, len, &off, 80, &w->mel_start)) return -10;
    if (vc_read_u16(base, len, &off, 80, &w->mel_end)) return -10;
    if (vc_read_f32(base, len, &off, w->mel_nz, &w->mel_packed)) return -10;

    for (int i = 0; i < 512; i++) {
        if (w->fft_bitrev[i] >= 512u) return -19;
    }
    size_t mel_sum = 0;
    for (int m = 0; m < 80; m++) {
        if (w->mel_start[m] > w->mel_end[m] || w->mel_end[m] > 257u) return -20;
        mel_sum += (size_t)(w->mel_end[m] - w->mel_start[m]);
    }
    if (mel_sum != (size_t)w->mel_nz) return -21;

    if (ver == 3u) {
        if (vc_align64_checked(&off, len)) return -11;
        if (vc_read_f32(base, len, &off, 32 * 2 * 5, &w->conv1_w)) return -11;
        if (vc_read_f32(base, len, &off, 32, &w->conv1_b)) return -11;
        if (vc_read_f32(base, len, &off, 32, &w->gn1_w)) return -11;
        if (vc_read_f32(base, len, &off, 32, &w->gn1_b)) return -11;
        if (vc_read_f32(base, len, &off, 48 * 3 * 32, &w->conv2_w)) return -11;
        if (vc_read_f32(base, len, &off, 48, &w->conv2_b)) return -11;
        if (vc_read_f32(base, len, &off, 48, &w->gn2_w)) return -11;
        if (vc_read_f32(base, len, &off, 48, &w->gn2_b)) return -11;
        if (vc_read_f32(base, len, &off, 64 * 3 * 48, &w->conv3_w)) return -11;
        if (vc_read_f32(base, len, &off, 64, &w->conv3_b)) return -11;
        if (vc_read_f32(base, len, &off, 64, &w->gn3_w)) return -11;
        if (vc_read_f32(base, len, &off, 64, &w->gn3_b)) return -11;
        if (vc_read_mat_v3(base, len, &off, VC_CHANNELS, 640, w->dtype, &w->proj_w)) return -12;
        if (vc_align64_checked(&off, len)) return -12;
        if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->proj_b)) return -12;
        if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->stem_ln_w)) return -12;
        if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->stem_ln_b)) return -12;

        for (int bi = 0; bi < VC_N_BLOCKS; bi++) {
            if (vc_align64_checked(&off, len)) return -13;
            if (vc_read_f32(base, len, &off, 5 * VC_CHANNELS, &w->dw_w[bi])) return -13;
            if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->dw_b[bi])) return -13;
            if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->blk_ln_w[bi])) return -13;
            if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->blk_ln_b[bi])) return -13;
            if (vc_read_mat_v3(base, len, &off, VC_HIDDEN, VC_CHANNELS, w->dtype, &w->pw1_w[bi])) return -14;
            if (vc_align64_checked(&off, len)) return -14;
            if (vc_read_f32(base, len, &off, VC_HIDDEN, &w->pw1_b[bi])) return -14;
            if (vc_read_mat_v3(base, len, &off, VC_CHANNELS, VC_HIDDEN, w->dtype, &w->pw2_w[bi])) return -15;
            if (vc_align64_checked(&off, len)) return -15;
            if (vc_read_f32(base, len, &off, VC_CHANNELS, &w->pw2_b[bi])) return -15;
        }

        for (int li = 0; li < VC_GRU_LAYERS; li++) {
            int in_d = (li == 0) ? VC_CHANNELS : VC_GRU_HIDDEN;
            if (vc_read_mat_v3(base, len, &off, 3 * VC_GRU_HIDDEN, in_d, w->dtype, &w->gru_ih[li])) return -16;
            if (vc_read_mat_v3(base, len, &off, 3 * VC_GRU_HIDDEN, VC_GRU_HIDDEN, w->dtype, &w->gru_hh[li])) return -16;
            if (vc_align64_checked(&off, len)) return -16;
            if (vc_read_f32(base, len, &off, 3 * VC_GRU_HIDDEN, &w->gru_bih[li])) return -16;
            if (vc_read_f32(base, len, &off, 3 * VC_GRU_HIDDEN, &w->gru_bhh[li])) return -16;
        }

        if (vc_align64_checked(&off, len)) return -17;
        if (vc_read_f32(base, len, &off, VC_GRU_HIDDEN, &w->out_ln_w)) return -17;
        if (vc_read_f32(base, len, &off, VC_GRU_HIDDEN, &w->out_ln_b)) return -17;
        if (vc_read_f32(base, len, &off, 12 * VC_GRU_HIDDEN, &w->cue_w)) return -17;
        if (vc_read_f32(base, len, &off, 12, &w->cue_b)) return -17;
        if (vc_read_f32(base, len, &off, 2 * VC_GRU_HIDDEN, &w->aux_w)) return -17;
        if (vc_read_f32(base, len, &off, 2, &w->aux_b)) return -17;
    } else {
        size_t f32_used = 0;
        size_t sc_used = 0;
#define VC_F16_F32(cnt, ptr) \
        if (vc_read_f16_pool(base, len, &off, (cnt), w->v4_f32, &f32_used, VC_V4_F32_POOL, &(ptr))) return -11

        if (vc_align64_checked(&off, len)) return -11;
        VC_F16_F32(32 * 2 * 5, w->conv1_w);
        VC_F16_F32(32, w->conv1_b);
        VC_F16_F32(32, w->gn1_w);
        VC_F16_F32(32, w->gn1_b);

        if (vc_align64_checked(&off, len)) return -11;
        if (vc_read_i8(base, len, &off, 48 * 96, &w->conv2_q)) return -11;
        if (vc_align64_checked(&off, len)) return -11;
        VC_F16_F32(48, w->conv2_sc);
        VC_F16_F32(48, w->conv2_b);
        VC_F16_F32(48, w->gn2_w);
        VC_F16_F32(48, w->gn2_b);

        if (vc_align64_checked(&off, len)) return -11;
        if (vc_read_i8(base, len, &off, 64 * 144, &w->conv3_q)) return -11;
        if (vc_align64_checked(&off, len)) return -11;
        VC_F16_F32(64, w->conv3_sc);
        VC_F16_F32(64, w->conv3_b);
        VC_F16_F32(64, w->gn3_w);
        VC_F16_F32(64, w->gn3_b);

        const int q8_gru = (w->flags & 8u) != 0u;
        const int q8_proj = (w->flags & 16u) != 0u;
        if (q8_proj) {
            if (vc_read_mat_v4_q8(base, len, &off, VC_CHANNELS, 640, &w->proj_w)) return -12;
        } else {
            if (vc_read_mat_v4_q4(base, len, &off, VC_CHANNELS, 640, w->v4_sc, &sc_used, VC_V4_SC_POOL, &w->proj_w)) return -12;
        }
        if (vc_align64_checked(&off, len)) return -12;
        VC_F16_F32(VC_CHANNELS, w->proj_b);
        VC_F16_F32(VC_CHANNELS, w->stem_ln_w);
        VC_F16_F32(VC_CHANNELS, w->stem_ln_b);

        for (int bi = 0; bi < VC_N_BLOCKS; bi++) {
            int hid = w->block_hidden[bi];
            if (vc_align64_checked(&off, len)) return -13;
            VC_F16_F32(5 * VC_CHANNELS, w->dw_w[bi]);
            VC_F16_F32(VC_CHANNELS, w->dw_b[bi]);
            VC_F16_F32(VC_CHANNELS, w->blk_ln_w[bi]);
            VC_F16_F32(VC_CHANNELS, w->blk_ln_b[bi]);
            if (vc_read_mat_v4_q4(base, len, &off, hid, VC_CHANNELS, w->v4_sc, &sc_used, VC_V4_SC_POOL, &w->pw1_w[bi])) return -14;
            if (vc_align64_checked(&off, len)) return -14;
            VC_F16_F32((size_t)hid, w->pw1_b[bi]);
            if (vc_read_mat_v4_q4(base, len, &off, VC_CHANNELS, hid, w->v4_sc, &sc_used, VC_V4_SC_POOL, &w->pw2_w[bi])) return -15;
            if (vc_align64_checked(&off, len)) return -15;
            VC_F16_F32(VC_CHANNELS, w->pw2_b[bi]);
        }

        for (int li = 0; li < VC_GRU_LAYERS; li++) {
            int in_d = (li == 0) ? VC_CHANNELS : VC_GRU_HIDDEN;
            if (q8_gru) {
                if (vc_read_mat_v4_q8(base, len, &off, 3 * VC_GRU_HIDDEN, in_d, &w->gru_ih[li])) return -16;
                if (vc_read_mat_v4_q8(base, len, &off, 3 * VC_GRU_HIDDEN, VC_GRU_HIDDEN, &w->gru_hh[li])) return -16;
            } else {
                if (vc_read_mat_v4_q4(base, len, &off, 3 * VC_GRU_HIDDEN, in_d, w->v4_sc, &sc_used, VC_V4_SC_POOL, &w->gru_ih[li])) return -16;
                if (vc_read_mat_v4_q4(base, len, &off, 3 * VC_GRU_HIDDEN, VC_GRU_HIDDEN, w->v4_sc, &sc_used, VC_V4_SC_POOL, &w->gru_hh[li])) return -16;
            }
            if (vc_align64_checked(&off, len)) return -16;
            VC_F16_F32(3 * VC_GRU_HIDDEN, w->gru_bih[li]);
            VC_F16_F32(3 * VC_GRU_HIDDEN, w->gru_bhh[li]);
        }

        if (vc_align64_checked(&off, len)) return -17;
        VC_F16_F32(VC_GRU_HIDDEN, w->out_ln_w);
        VC_F16_F32(VC_GRU_HIDDEN, w->out_ln_b);
        VC_F16_F32(12 * VC_GRU_HIDDEN, w->cue_w);
        VC_F16_F32(12, w->cue_b);
        VC_F16_F32(2 * VC_GRU_HIDDEN, w->aux_w);
        VC_F16_F32(2, w->aux_b);
#undef VC_F16_F32
    }

    if (vc_align64_checked(&off, len) || off != (size_t)w->total_bytes) return -18;
    return 0;
}

/* --- Per-call streaming state --- */

#define VC_RING_BLOCKS 13
#define VC_Q4_FRAME_BYTES 120 /* 104B nibbles (6x32 + 16) + 14B FP16 scales (7) + 2B pad */
#define VC_Q8_FRAME_BYTES 236
#define VC_F16_FRAME_BYTES (VC_CHANNELS * 2)

enum {
    VC_RING_Q4 = 0,
    VC_RING_Q8 = 1,
    VC_RING_FP16 = 2
};

static inline int vc_ring_mode(const vc_weights_t *w) {
    if (!w) return VC_RING_Q8;
    if (w->dtype == VC_DTYPE_FP16) return VC_RING_FP16;
    if (w->version >= 4u && (w->flags & 1u)) return VC_RING_Q4;
    return VC_RING_Q8;
}

static inline uint32_t vc_ring_frame_bytes(const vc_weights_t *w) {
    int mode = vc_ring_mode(w);
    if (mode == VC_RING_FP16) return VC_F16_FRAME_BYTES;
    if (mode == VC_RING_Q4) return VC_Q4_FRAME_BYTES;
    return VC_Q8_FRAME_BYTES;
}

static const int VC_DILATIONS[VC_N_BLOCKS] = {1, 2, 4, 8, 16};
static const int VC_RING_OFFSETS[VC_N_BLOCKS] = {0, 4, 12, 28, 60};
static const int VC_RING_LENS[VC_N_BLOCKS] = {4, 8, 16, 32, 64};

struct vc_stream {
    const vc_weights_t *w;
    vc_gate_config_t cfg;
    uint32_t ring_frame_bytes;
    uint32_t ring_bytes;
    uint16_t ring_pos[VC_N_BLOCKS];
    uint16_t ring_mode;
    uint8_t cue_seen;
    uint8_t idle_quiet_run;
    uint8_t gate_hist_len;
    uint8_t gate_hist_pos;
    uint8_t sil_quiet_run;
    uint8_t imp_cue_seen;
    uint8_t onset_quiet_run;
    uint8_t onset_loud_ns_run;
    uint8_t onset_armed;
    uint8_t onset_rem;
    uint8_t pad_gate[2];
    float last_pcm_rms2;
    float prev_sp;
    float pcm_buf[240];
    float gru_h[VC_GRU_LAYERS][VC_GRU_HIDDEN];
    float gate_hist[6][VC_N_CLASSES];
    uint8_t ring_data[];
};

VC_API void vc_gate_config_default(vc_gate_config_t *cfg) {
    if (!cfg) return;
    cfg->vad_threshold = 0.50f;
    cfg->speech_confirm_threshold = 0.63f;
    cfg->speech_override_threshold = 0.86f;
    cfg->suppress_mask = 0x3FEu;
    cfg->speech_override_mask = (1u << VC_CLS_MUSIC_SINGING) | (1u << VC_CLS_NON_SPEECH_ALERT);
    cfg->class_thresholds[VC_CLS_LAUGHTER] = 0.08f;
    cfg->class_thresholds[VC_CLS_SIGH] = 0.14f;
    cfg->class_thresholds[VC_CLS_COUGH] = 0.06f;
    cfg->class_thresholds[VC_CLS_THROAT_CLEARING] = 0.06f;
    cfg->class_thresholds[VC_CLS_SNEEZE] = 0.06f;
    cfg->class_thresholds[VC_CLS_SNIFF] = 0.08f;
    cfg->class_thresholds[VC_CLS_BREATHING] = 0.16f;
    cfg->class_thresholds[VC_CLS_MUSIC_SINGING] = 0.16f;
    cfg->class_thresholds[VC_CLS_CRYING_SOBBING] = 0.08f;
    cfg->class_thresholds[VC_CLS_NON_SPEECH_ALERT] = 0.18f;
    cfg->class_hangover[VC_CLS_LAUGHTER] = 6;
    cfg->class_hangover[VC_CLS_SIGH] = 2;
    cfg->class_hangover[VC_CLS_COUGH] = 4;
    cfg->class_hangover[VC_CLS_THROAT_CLEARING] = 4;
    cfg->class_hangover[VC_CLS_SNEEZE] = 4;
    cfg->class_hangover[VC_CLS_SNIFF] = 4;
    cfg->class_hangover[VC_CLS_BREATHING] = 2;
    cfg->class_hangover[VC_CLS_MUSIC_SINGING] = 2;
    cfg->class_hangover[VC_CLS_CRYING_SOBBING] = 4;
    cfg->class_hangover[VC_CLS_NON_SPEECH_ALERT] = 4;
    cfg->idle_reset_frames = 25;
}

VC_API size_t vc_stream_size(const vc_weights_t *w) {
    uint32_t fb = vc_ring_frame_bytes(w);
    size_t sz = sizeof(vc_stream_t) + (size_t)VC_RING_TOTAL_FRAMES * (size_t)fb;
    return (sz + 15u) & ~(size_t)15u;
}

static void vc_reset_model_state(vc_stream_t *s) {
    vc_zero(s->ring_pos, sizeof(s->ring_pos));
    vc_zero(s->gru_h, sizeof(s->gru_h));
    vc_zero(s->ring_data, s->ring_bytes);
    s->cue_seen = 0;
    s->imp_cue_seen = 0;
    s->idle_quiet_run = 0;
    s->sil_quiet_run = 0;
}

VC_API void vc_stream_reset(vc_stream_t *s) {
    if (!s) return;
    vc_zero(s->pcm_buf, sizeof(s->pcm_buf));
    vc_zero(s->gate_hist, sizeof(s->gate_hist));
    s->gate_hist_len = 0;
    s->gate_hist_pos = 0;
    s->onset_quiet_run = 0;
    s->onset_loud_ns_run = 0;
    s->onset_armed = 1;
    s->onset_rem = 0;
    s->last_pcm_rms2 = 0.0f;
    s->prev_sp = 0.0f;
    vc_reset_model_state(s);
}

VC_API int vc_stream_init(vc_stream_t *s, const vc_weights_t *w, const vc_gate_config_t *cfg) {
    if (!s || !w || ((uintptr_t)s & 15u) != 0u) return -1;
    s->w = w;
    if (cfg) {
        s->cfg = *cfg;
    } else {
        vc_gate_config_default(&s->cfg);
    }
    s->ring_mode = (uint16_t)vc_ring_mode(w);
    s->ring_frame_bytes = vc_ring_frame_bytes(w);
    s->ring_bytes = (uint32_t)VC_RING_TOTAL_FRAMES * s->ring_frame_bytes;
    vc_stream_reset(s);
    return 0;
}

VC_API void vc_stream_set_idle_reset(vc_stream_t *s, int idle_reset_frames) {
    if (!s) return;
    if (idle_reset_frames < 0) idle_reset_frames = 0;
    if (idle_reset_frames > 255) idle_reset_frames = 255;
    s->cfg.idle_reset_frames = (uint8_t)idle_reset_frames;
}

/* --- SIMD Packed Ring Cache Pack / Unpack (Q4 block-32, Q8 block-16, FP16) --- */

static VC_NOINLINE void vc_ring_pack_q4(uint8_t *dst, const float *x) {
    uint8_t *q = dst;
    uint16_t *sc = (uint16_t *)(dst + 104);
    /* 6 full 32-channel blocks -> 16B packed nibbles each (lo=0..15, hi=16..31, bias +8) */
    for (int b = 0; b < 6; b++) {
        const float *xb = x + b * 32;
        uint8_t *qb = q + b * 16;
#if defined(VC_USE_NEON)
        float32x4_t x0 = vld1q_f32(xb + 0),  x1 = vld1q_f32(xb + 4);
        float32x4_t x2 = vld1q_f32(xb + 8),  x3 = vld1q_f32(xb + 12);
        float32x4_t x4 = vld1q_f32(xb + 16), x5 = vld1q_f32(xb + 20);
        float32x4_t x6 = vld1q_f32(xb + 24), x7 = vld1q_f32(xb + 28);
        float32x4_t m0 = vmaxq_f32(vmaxq_f32(vabsq_f32(x0), vabsq_f32(x1)), vmaxq_f32(vabsq_f32(x2), vabsq_f32(x3)));
        float32x4_t m1 = vmaxq_f32(vmaxq_f32(vabsq_f32(x4), vabsq_f32(x5)), vmaxq_f32(vabsq_f32(x6), vabsq_f32(x7)));
        float amax = vmaxvq_f32(vmaxq_f32(m0, m1));
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 7.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[b] = hsc;
        float inv = (fsc > 0.0f) ? (1.0f / fsc) : 0.0f;
        float32x4_t vinv = vdupq_n_f32(inv);
        float32x4_t c8 = vdupq_n_f32(8.0f), c1 = vdupq_n_f32(1.0f), c15 = vdupq_n_f32(15.0f);
#define VC_Q4C(v) vqmovn_s32(vcvtnq_s32_f32(vminq_f32(vmaxq_f32(vfmaq_f32(c8, (v), vinv), c1), c15)))
        int16x8_t lo0 = vcombine_s16(VC_Q4C(x0), VC_Q4C(x1));
        int16x8_t lo1 = vcombine_s16(VC_Q4C(x2), VC_Q4C(x3));
        int16x8_t hi0 = vcombine_s16(VC_Q4C(x4), VC_Q4C(x5));
        int16x8_t hi1 = vcombine_s16(VC_Q4C(x6), VC_Q4C(x7));
#undef VC_Q4C
        uint8x16_t qlo = vreinterpretq_u8_s8(vcombine_s8(vqmovn_s16(lo0), vqmovn_s16(lo1)));
        uint8x16_t qhi = vreinterpretq_u8_s8(vcombine_s8(vqmovn_s16(hi0), vqmovn_s16(hi1)));
        vst1q_u8(qb, vorrq_u8(qlo, vshlq_n_u8(qhi, 4)));
#elif defined(VC_USE_WASM_SIMD)
        v128_t x0 = wasm_v128_load(xb + 0),  x1 = wasm_v128_load(xb + 4);
        v128_t x2 = wasm_v128_load(xb + 8),  x3 = wasm_v128_load(xb + 12);
        v128_t x4 = wasm_v128_load(xb + 16), x5 = wasm_v128_load(xb + 20);
        v128_t x6 = wasm_v128_load(xb + 24), x7 = wasm_v128_load(xb + 28);
        v128_t m0 = wasm_f32x4_max(wasm_f32x4_max(wasm_f32x4_abs(x0), wasm_f32x4_abs(x1)),
                                   wasm_f32x4_max(wasm_f32x4_abs(x2), wasm_f32x4_abs(x3)));
        v128_t m1 = wasm_f32x4_max(wasm_f32x4_max(wasm_f32x4_abs(x4), wasm_f32x4_abs(x5)),
                                   wasm_f32x4_max(wasm_f32x4_abs(x6), wasm_f32x4_abs(x7)));
        v128_t mx = wasm_f32x4_max(m0, m1);
        float a0 = wasm_f32x4_extract_lane(mx, 0), a1 = wasm_f32x4_extract_lane(mx, 1);
        float a2 = wasm_f32x4_extract_lane(mx, 2), a3 = wasm_f32x4_extract_lane(mx, 3);
        float amax = (a0 > a1 ? a0 : a1); float am2 = (a2 > a3 ? a2 : a3); if (am2 > amax) amax = am2;
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 7.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[b] = hsc;
        float inv = (fsc > 0.0f) ? (1.0f / fsc) : 0.0f;
        v128_t vinv = wasm_f32x4_splat(inv), c8 = wasm_f32x4_splat(8.0f);
        v128_t c1 = wasm_f32x4_splat(1.0f), c15 = wasm_f32x4_splat(15.0f);
#define VC_WQ4(v) wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(wasm_f32x4_min(wasm_f32x4_max(wasm_f32x4_add(wasm_f32x4_mul((v), vinv), c8), c1), c15)))
        v128_t qlo = wasm_u8x16_narrow_i16x8(wasm_i16x8_narrow_i32x4(VC_WQ4(x0), VC_WQ4(x1)),
                                             wasm_i16x8_narrow_i32x4(VC_WQ4(x2), VC_WQ4(x3)));
        v128_t qhi = wasm_u8x16_narrow_i16x8(wasm_i16x8_narrow_i32x4(VC_WQ4(x4), VC_WQ4(x5)),
                                             wasm_i16x8_narrow_i32x4(VC_WQ4(x6), VC_WQ4(x7)));
#undef VC_WQ4
        wasm_v128_store(qb, wasm_v128_or(qlo, wasm_i8x16_shl(qhi, 4)));
#else
        float amax = 0.0f;
        for (int i = 0; i < 32; i++) {
            float a = vc_fabsf(xb[i]);
            if (a > amax) amax = a;
        }
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 7.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[b] = hsc;
        float inv = (fsc > 0.0f) ? (1.0f / fsc) : 0.0f;
        for (int i = 0; i < 16; i++) {
            float v0 = xb[i] * inv;
            float v1 = xb[i + 16] * inv;
            int32_t q0 = (int32_t)(v0 >= 0.0f ? (v0 + 0.5f) : (v0 - 0.5f));
            int32_t q1 = (int32_t)(v1 >= 0.0f ? (v1 + 0.5f) : (v1 - 0.5f));
            if (q0 > 7) q0 = 7;
            if (q0 < -7) q0 = -7;
            if (q1 > 7) q1 = 7;
            if (q1 < -7) q1 = -7;
            qb[i] = (uint8_t)(((q0 + 8) & 0x0F) | (((q1 + 8) & 0x0F) << 4));
        }
#endif
    }
    /* Tail 16-channel block (channels 192..207) -> 8B packed nibbles (lo=0..7, hi=8..15) */
    {
        const float *xb = x + 192;
        uint8_t *qb = q + 96;
        float amax = 0.0f;
        for (int i = 0; i < 16; i++) {
            float a = vc_fabsf(xb[i]);
            if (a > amax) amax = a;
        }
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 7.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[6] = hsc;
        float inv = (fsc > 0.0f) ? (1.0f / fsc) : 0.0f;
        for (int i = 0; i < 8; i++) {
            float v0 = xb[i] * inv;
            float v1 = xb[i + 8] * inv;
            int32_t q0 = (int32_t)(v0 >= 0.0f ? (v0 + 0.5f) : (v0 - 0.5f));
            int32_t q1 = (int32_t)(v1 >= 0.0f ? (v1 + 0.5f) : (v1 - 0.5f));
            if (q0 > 7) q0 = 7;
            if (q0 < -7) q0 = -7;
            if (q1 > 7) q1 = 7;
            if (q1 < -7) q1 = -7;
            qb[i] = (uint8_t)(((q0 + 8) & 0x0F) | (((q1 + 8) & 0x0F) << 4));
        }
    }
}

static VC_NOINLINE void vc_ring_acc_q4(float *acc, const uint8_t *src, const float *dw) {
    const uint8_t *q = src;
    const uint16_t *sc = (const uint16_t *)(src + 104);
#if defined(VC_USE_NEON)
    const uint8x16_t mask0f = vdupq_n_u8(0x0Fu);
    const int8x16_t bias8 = vdupq_n_s8(8);
#elif defined(VC_USE_WASM_SIMD)
    const v128_t mask0f = wasm_i8x16_splat(0x0F);
    const v128_t bias8 = wasm_i8x16_splat(8);
#endif
    for (int b = 0; b < 6; b++) {
        float fsc = vc_f16_to_f32(sc[b]);
        if (fsc == 0.0f) continue;
        const uint8_t *qb = q + b * 16;
        const float *wb = dw + b * 32;
        float *ab = acc + b * 32;
#if defined(VC_USE_NEON)
        uint8x16_t p = vld1q_u8(qb);
        int8x16_t qlo = vsubq_s8(vreinterpretq_s8_u8(vandq_u8(p, mask0f)), bias8);
        int8x16_t qhi = vsubq_s8(vreinterpretq_s8_u8(vshrq_n_u8(p, 4)), bias8);
        float32x4_t sv = vdupq_n_f32(fsc);
        int16x8_t l0 = vmovl_s8(vget_low_s8(qlo)), l1 = vmovl_s8(vget_high_s8(qlo));
        int16x8_t h0 = vmovl_s8(vget_low_s8(qhi)), h1 = vmovl_s8(vget_high_s8(qhi));
        vst1q_f32(ab + 0,  vfmaq_f32(vld1q_f32(ab + 0),  vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(l0))),  sv), vld1q_f32(wb + 0)));
        vst1q_f32(ab + 4,  vfmaq_f32(vld1q_f32(ab + 4),  vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(l0))), sv), vld1q_f32(wb + 4)));
        vst1q_f32(ab + 8,  vfmaq_f32(vld1q_f32(ab + 8),  vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(l1))),  sv), vld1q_f32(wb + 8)));
        vst1q_f32(ab + 12, vfmaq_f32(vld1q_f32(ab + 12), vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(l1))), sv), vld1q_f32(wb + 12)));
        vst1q_f32(ab + 16, vfmaq_f32(vld1q_f32(ab + 16), vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(h0))),  sv), vld1q_f32(wb + 16)));
        vst1q_f32(ab + 20, vfmaq_f32(vld1q_f32(ab + 20), vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(h0))), sv), vld1q_f32(wb + 20)));
        vst1q_f32(ab + 24, vfmaq_f32(vld1q_f32(ab + 24), vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(h1))),  sv), vld1q_f32(wb + 24)));
        vst1q_f32(ab + 28, vfmaq_f32(vld1q_f32(ab + 28), vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(h1))), sv), vld1q_f32(wb + 28)));
#elif defined(VC_USE_WASM_SIMD)
        v128_t p = wasm_v128_load(qb);
        v128_t qlo = wasm_i8x16_sub(wasm_v128_and(p, mask0f), bias8);
        v128_t qhi = wasm_i8x16_sub(wasm_u8x16_shr(p, 4), bias8);
        v128_t sv = wasm_f32x4_splat(fsc);
        v128_t l0 = wasm_i16x8_extend_low_i8x16(qlo), l1 = wasm_i16x8_extend_high_i8x16(qlo);
        v128_t h0 = wasm_i16x8_extend_low_i8x16(qhi), h1 = wasm_i16x8_extend_high_i8x16(qhi);
        wasm_v128_store(ab + 0,  wasm_f32x4_add(wasm_v128_load(ab + 0),  wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(l0)),  sv), wasm_v128_load(wb + 0))));
        wasm_v128_store(ab + 4,  wasm_f32x4_add(wasm_v128_load(ab + 4),  wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(l0)), sv), wasm_v128_load(wb + 4))));
        wasm_v128_store(ab + 8,  wasm_f32x4_add(wasm_v128_load(ab + 8),  wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(l1)),  sv), wasm_v128_load(wb + 8))));
        wasm_v128_store(ab + 12, wasm_f32x4_add(wasm_v128_load(ab + 12), wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(l1)), sv), wasm_v128_load(wb + 12))));
        wasm_v128_store(ab + 16, wasm_f32x4_add(wasm_v128_load(ab + 16), wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(h0)),  sv), wasm_v128_load(wb + 16))));
        wasm_v128_store(ab + 20, wasm_f32x4_add(wasm_v128_load(ab + 20), wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(h0)), sv), wasm_v128_load(wb + 20))));
        wasm_v128_store(ab + 24, wasm_f32x4_add(wasm_v128_load(ab + 24), wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(h1)),  sv), wasm_v128_load(wb + 24))));
        wasm_v128_store(ab + 28, wasm_f32x4_add(wasm_v128_load(ab + 28), wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(h1)), sv), wasm_v128_load(wb + 28))));
#else
        for (int i = 0; i < 16; i++) {
            uint8_t bv = qb[i];
            ab[i]      += ((float)((int)(bv & 0x0Fu) - 8) * fsc) * wb[i];
            ab[i + 16] += ((float)((int)(bv >> 4) - 8) * fsc) * wb[i + 16];
        }
#endif
    }
    /* Tail 16-channel block (channels 192..207) */
    {
        float fsc = vc_f16_to_f32(sc[6]);
        if (fsc != 0.0f) {
            const uint8_t *qb = q + 96;
            const float *wb = dw + 192;
            float *ab = acc + 192;
            for (int i = 0; i < 8; i++) {
                uint8_t bv = qb[i];
                ab[i]     += ((float)((int)(bv & 0x0Fu) - 8) * fsc) * wb[i];
                ab[i + 8] += ((float)((int)(bv >> 4) - 8) * fsc) * wb[i + 8];
            }
        }
    }
}

static VC_NOINLINE void vc_ring_pack_q8(uint8_t *dst, const float *x) {
    int8_t *q = (int8_t *)dst;
    uint16_t *sc = (uint16_t *)(dst + 208);
    for (int b = 0; b < VC_RING_BLOCKS; b++) {
        const float *xb = x + b * 16;
#if defined(VC_USE_NEON)
        float32x4_t x0 = vld1q_f32(xb + 0), x1 = vld1q_f32(xb + 4);
        float32x4_t x2 = vld1q_f32(xb + 8), x3 = vld1q_f32(xb + 12);
        float32x4_t mx = vmaxq_f32(vmaxq_f32(vabsq_f32(x0), vabsq_f32(x1)),
                                   vmaxq_f32(vabsq_f32(x2), vabsq_f32(x3)));
        float amax = vmaxvq_f32(mx);
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 127.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[b] = hsc;
        float inv = (fsc > 0.0f) ? (1.0f / fsc) : 0.0f;
        float32x4_t vinv = vdupq_n_f32(inv);
        int16x8_t p0 = vcombine_s16(vqmovn_s32(vcvtnq_s32_f32(vmulq_f32(x0, vinv))),
                                    vqmovn_s32(vcvtnq_s32_f32(vmulq_f32(x1, vinv))));
        int16x8_t p1 = vcombine_s16(vqmovn_s32(vcvtnq_s32_f32(vmulq_f32(x2, vinv))),
                                    vqmovn_s32(vcvtnq_s32_f32(vmulq_f32(x3, vinv))));
        vst1q_s8(q + b * 16, vcombine_s8(vqmovn_s16(p0), vqmovn_s16(p1)));
#elif defined(VC_USE_WASM_SIMD)
        v128_t x0 = wasm_v128_load(xb + 0), x1 = wasm_v128_load(xb + 4);
        v128_t x2 = wasm_v128_load(xb + 8), x3 = wasm_v128_load(xb + 12);
        v128_t mx = wasm_f32x4_max(wasm_f32x4_max(wasm_f32x4_abs(x0), wasm_f32x4_abs(x1)),
                                   wasm_f32x4_max(wasm_f32x4_abs(x2), wasm_f32x4_abs(x3)));
        float m0 = wasm_f32x4_extract_lane(mx, 0), m1 = wasm_f32x4_extract_lane(mx, 1);
        float m2 = wasm_f32x4_extract_lane(mx, 2), m3 = wasm_f32x4_extract_lane(mx, 3);
        float amax = (m0 > m1 ? m0 : m1); float am2 = (m2 > m3 ? m2 : m3); if (am2 > amax) amax = am2;
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 127.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[b] = hsc;
        float inv = (fsc > 0.0f) ? (1.0f / fsc) : 0.0f;
        v128_t vinv = wasm_f32x4_splat(inv);
        v128_t p0 = wasm_i16x8_narrow_i32x4(wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(wasm_f32x4_mul(x0, vinv))),
                                            wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(wasm_f32x4_mul(x1, vinv))));
        v128_t p1 = wasm_i16x8_narrow_i32x4(wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(wasm_f32x4_mul(x2, vinv))),
                                            wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(wasm_f32x4_mul(x3, vinv))));
        wasm_v128_store(q + b * 16, wasm_i8x16_narrow_i16x8(p0, p1));
#else
        float amax = 0.0f;
        for (int i = 0; i < 16; i++) {
            float a = vc_fabsf(xb[i]);
            if (a > amax) amax = a;
        }
        uint16_t hsc = vc_f32_to_f16(amax * (1.0f / 127.0f));
        float fsc = vc_f16_to_f32(hsc);
        sc[b] = hsc;
        int8_t *qb = q + b * 16;
        if (fsc > 0.0f) {
            float inv = 1.0f / fsc;
            for (int i = 0; i < 16; i++) {
                float v = xb[i] * inv;
                int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
                if (iv > 127) iv = 127;
                if (iv < -127) iv = -127;
                qb[i] = (int8_t)iv;
            }
        } else {
            for (int i = 0; i < 16; i++) qb[i] = 0;
        }
#endif
    }
}

static VC_NOINLINE void vc_ring_acc_q8(float *acc, const uint8_t *src, const float *dw) {
    const int8_t *q = (const int8_t *)src;
    const uint16_t *sc = (const uint16_t *)(src + 208);
    for (int b = 0; b < VC_RING_BLOCKS; b++) {
        float fsc = vc_f16_to_f32(sc[b]);
        if (fsc == 0.0f) continue;
        const int8_t *qb = q + b * 16;
        const float *wb = dw + b * 16;
        float *ab = acc + b * 16;
#if defined(VC_USE_NEON)
        int8x16_t qv = vld1q_s8(qb);
        int16x8_t lo16 = vmovl_s8(vget_low_s8(qv));
        int16x8_t hi16 = vmovl_s8(vget_high_s8(qv));
        float32x4_t sv = vdupq_n_f32(fsc);
        vst1q_f32(ab + 0,  vfmaq_f32(vld1q_f32(ab + 0),  vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(lo16))),  sv), vld1q_f32(wb + 0)));
        vst1q_f32(ab + 4,  vfmaq_f32(vld1q_f32(ab + 4),  vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(lo16))), sv), vld1q_f32(wb + 4)));
        vst1q_f32(ab + 8,  vfmaq_f32(vld1q_f32(ab + 8),  vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(hi16))),  sv), vld1q_f32(wb + 8)));
        vst1q_f32(ab + 12, vfmaq_f32(vld1q_f32(ab + 12), vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(hi16))), sv), vld1q_f32(wb + 12)));
#elif defined(VC_USE_WASM_SIMD)
        v128_t qv = wasm_v128_load(qb);
        v128_t lo16 = wasm_i16x8_extend_low_i8x16(qv);
        v128_t hi16 = wasm_i16x8_extend_high_i8x16(qv);
        v128_t sv = wasm_f32x4_splat(fsc);
        wasm_v128_store(ab + 0,  wasm_f32x4_add(wasm_v128_load(ab + 0),  wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(lo16)),  sv), wasm_v128_load(wb + 0))));
        wasm_v128_store(ab + 4,  wasm_f32x4_add(wasm_v128_load(ab + 4),  wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(lo16)), sv), wasm_v128_load(wb + 4))));
        wasm_v128_store(ab + 8,  wasm_f32x4_add(wasm_v128_load(ab + 8),  wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(hi16)),  sv), wasm_v128_load(wb + 8))));
        wasm_v128_store(ab + 12, wasm_f32x4_add(wasm_v128_load(ab + 12), wasm_f32x4_mul(wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(hi16)), sv), wasm_v128_load(wb + 12))));
#else
        for (int i = 0; i < 16; i++) ab[i] += ((float)qb[i] * fsc) * wb[i];
#endif
    }
}

static VC_NOINLINE void vc_ring_pack_f16(uint8_t *dst, const float *x) {
#if defined(VC_USE_FP16_NEON)
    uint16_t *h = (uint16_t *)dst;
    const float32x4_t c_hi = vdupq_n_f32(65504.0f), c_lo = vdupq_n_f32(-65504.0f);
    for (int c = 0; c < VC_CHANNELS; c += 8) {
        float32x4_t v0 = vmaxq_f32(vminq_f32(vld1q_f32(x + c),     c_hi), c_lo);
        float32x4_t v1 = vmaxq_f32(vminq_f32(vld1q_f32(x + c + 4), c_hi), c_lo);
        vst1q_u16(h + c, vreinterpretq_u16_f16(vcombine_f16(vcvt_f16_f32(v0), vcvt_f16_f32(v1))));
    }
#else
    uint16_t *h = (uint16_t *)dst;
    for (int c = 0; c < VC_CHANNELS; c++) h[c] = vc_f32_to_f16(x[c]);
#endif
}

static VC_NOINLINE void vc_ring_acc_f16(float *acc, const uint8_t *src, const float *dw) {
#if defined(VC_USE_FP16_NEON)
    const uint16_t *h = (const uint16_t *)src;
    for (int c = 0; c < VC_CHANNELS; c += 8) {
        float16x8_t hv = vreinterpretq_f16_u16(vld1q_u16(h + c));
        vst1q_f32(acc + c,     vfmaq_f32(vld1q_f32(acc + c),     vcvt_f32_f16(vget_low_f16(hv)),  vld1q_f32(dw + c)));
        vst1q_f32(acc + c + 4, vfmaq_f32(vld1q_f32(acc + c + 4), vcvt_f32_f16(vget_high_f16(hv)), vld1q_f32(dw + c + 4)));
    }
#elif defined(VC_USE_AVX2) && defined(VC_USE_F16C)
    const uint16_t *h = (const uint16_t *)src;
    for (int c = 0; c < VC_CHANNELS; c += 8) {
        __m256 xv = _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(h + c)));
        __m256 wv = _mm256_loadu_ps(dw + c);
        __m256 av = _mm256_loadu_ps(acc + c);
#if defined(__FMA__)
        _mm256_storeu_ps(acc + c, _mm256_fmadd_ps(xv, wv, av));
#else
        _mm256_storeu_ps(acc + c, _mm256_add_ps(_mm256_mul_ps(xv, wv), av));
#endif
    }
#else
    const uint16_t *h = (const uint16_t *)src;
    for (int c = 0; c < VC_CHANNELS; c++) acc[c] += vc_f16_to_f32(h[c]) * dw[c];
#endif
}

/* --- 8-Row Interleaved Asymmetric Q4_0 GEMV (NEON SDOT / AVX2 VPMADDUBSW / WASM SIMD128 / ISO C99) --- */

static VC_NOINLINE void vc_gemv_q4_0(
    const vc_mat_t *m, const float *x, const float *bias, float *out
) {
    const int out_d = m->out_dim;
    const int in_d = m->in_dim;
    const uint8_t *wp = (const uint8_t *)m->q;
    const float *wsc = m->sc;
    const float *wmn = m->row_sum;
    const int n_full = in_d >> 5;
    const int has_tail = (in_d & 16) != 0;

    /* Symmetric activation quant + exact FP32 sum in one pass */
#if defined(VC_USE_NEON)
    float32x4_t vmax0 = vdupq_n_f32(0.0f), vmax1 = vdupq_n_f32(0.0f);
    float32x4_t vsum0 = vdupq_n_f32(0.0f), vsum1 = vdupq_n_f32(0.0f);
    for (int i = 0; i < in_d; i += 8) {
        float32x4_t v0 = vld1q_f32(x + i), v1 = vld1q_f32(x + i + 4);
        vmax0 = vmaxq_f32(vmax0, vabsq_f32(v0));
        vmax1 = vmaxq_f32(vmax1, vabsq_f32(v1));
        vsum0 = vaddq_f32(vsum0, v0);
        vsum1 = vaddq_f32(vsum1, v1);
    }
    const float amax = vmaxvq_f32(vmaxq_f32(vmax0, vmax1));
    const float xsum = vaddvq_f32(vaddq_f32(vsum0, vsum1));
#elif defined(VC_USE_WASM_SIMD)
    v128_t vmax0 = wasm_f32x4_splat(0.0f), vsum0 = wasm_f32x4_splat(0.0f);
    for (int i = 0; i < in_d; i += 4) {
        v128_t v0 = wasm_v128_load(x + i);
        vmax0 = wasm_f32x4_max(vmax0, wasm_f32x4_abs(v0));
        vsum0 = wasm_f32x4_add(vsum0, v0);
    }
    float a0 = wasm_f32x4_extract_lane(vmax0, 0), a1 = wasm_f32x4_extract_lane(vmax0, 1);
    float a2 = wasm_f32x4_extract_lane(vmax0, 2), a3 = wasm_f32x4_extract_lane(vmax0, 3);
    float amax = (a0 > a1 ? a0 : a1); float am2 = (a2 > a3 ? a2 : a3); if (am2 > amax) amax = am2;
    const float xsum = wasm_f32x4_extract_lane(vsum0, 0) + wasm_f32x4_extract_lane(vsum0, 1) +
                       wasm_f32x4_extract_lane(vsum0, 2) + wasm_f32x4_extract_lane(vsum0, 3);
#else
    float amax = 0.0f, xsum = 0.0f;
    for (int i = 0; i < in_d; i++) {
        float v = x[i];
        float a = vc_fabsf(v);
        if (a > amax) amax = a;
        xsum += v;
    }
#endif

#if defined(VC_USE_WASM_SIMD)
    int16_t xq16[640];
    const float xsc = amax * (1.0f / 16383.0f);
    const float inv = (xsc > 1e-12f) ? (1.0f / xsc) : 0.0f;
    v128_t vinv = wasm_f32x4_splat(inv);
    v128_t vmin_q = wasm_f32x4_splat(-16383.0f), vmax_q = wasm_f32x4_splat(16383.0f);
    for (int i = 0; i < in_d; i += 8) {
        v128_t f0 = wasm_f32x4_max(wasm_f32x4_min(wasm_f32x4_mul(wasm_v128_load(x + i),     vinv), vmax_q), vmin_q);
        v128_t f1 = wasm_f32x4_max(wasm_f32x4_min(wasm_f32x4_mul(wasm_v128_load(x + i + 4), vinv), vmax_q), vmin_q);
        wasm_v128_store(xq16 + i, wasm_i16x8_narrow_i32x4(
            wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(f0)),
            wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(f1))
        ));
    }
    const v128_t mask0f = wasm_i8x16_splat(0x0F);
    const v128_t vxsc = wasm_f32x4_splat(xsc);
    const v128_t vxsum = wasm_f32x4_splat(xsum);
    for (int r = 0; r < out_d; r += 8) {
        v128_t d0 = wasm_i32x4_splat(0), d1 = wasm_i32x4_splat(0), d2 = wasm_i32x4_splat(0), d3 = wasm_i32x4_splat(0);
        v128_t d4 = wasm_i32x4_splat(0), d5 = wasm_i32x4_splat(0), d6 = wasm_i32x4_splat(0), d7 = wasm_i32x4_splat(0);
        for (int b = 0; b < n_full; b++) {
            const int16_t *xb = xq16 + (b << 5);
            v128_t x0 = wasm_v128_load(xb + 0),  x1 = wasm_v128_load(xb + 8);
            v128_t x2 = wasm_v128_load(xb + 16), x3 = wasm_v128_load(xb + 24);
#define VC_WQ4_ROW(DR, OFF) do { \
    v128_t p = wasm_v128_load(wp + (OFF)); \
    v128_t lo = wasm_v128_and(p, mask0f); \
    v128_t hi = wasm_u8x16_shr(p, 4); \
    (DR) = wasm_i32x4_add((DR), wasm_i32x4_add( \
        wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_u16x8_extend_low_u8x16(lo), x0), \
                       wasm_i32x4_dot_i16x8(wasm_u16x8_extend_high_u8x16(lo), x1)), \
        wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_u16x8_extend_low_u8x16(hi), x2), \
                       wasm_i32x4_dot_i16x8(wasm_u16x8_extend_high_u8x16(hi), x3)))); \
} while (0)
            VC_WQ4_ROW(d0, 0);   VC_WQ4_ROW(d1, 16);  VC_WQ4_ROW(d2, 32);  VC_WQ4_ROW(d3, 48);
            VC_WQ4_ROW(d4, 64);  VC_WQ4_ROW(d5, 80);  VC_WQ4_ROW(d6, 96);  VC_WQ4_ROW(d7, 112);
#undef VC_WQ4_ROW
            wp += 128;
        }
        if (has_tail) {
            const int16_t *xb = xq16 + (n_full << 5);
            v128_t x0 = wasm_v128_load(xb + 0), x1 = wasm_v128_load(xb + 8);
#define VC_WQ4_TAIL(DR, OFF) do { \
    v128_t p = wasm_v128_load64_zero(wp + (OFF)); \
    v128_t lo = wasm_v128_and(p, mask0f); \
    v128_t hi = wasm_u8x16_shr(p, 4); \
    (DR) = wasm_i32x4_add((DR), wasm_i32x4_add( \
        wasm_i32x4_dot_i16x8(wasm_u16x8_extend_low_u8x16(lo), x0), \
        wasm_i32x4_dot_i16x8(wasm_u16x8_extend_low_u8x16(hi), x1))); \
} while (0)
            VC_WQ4_TAIL(d0, 0);  VC_WQ4_TAIL(d1, 8);  VC_WQ4_TAIL(d2, 16); VC_WQ4_TAIL(d3, 24);
            VC_WQ4_TAIL(d4, 32); VC_WQ4_TAIL(d5, 40); VC_WQ4_TAIL(d6, 48); VC_WQ4_TAIL(d7, 56);
#undef VC_WQ4_TAIL
            wp += 64;
        }
#define VC_WH4(A, B, C, D, OUT4) do { \
    v128_t t0 = wasm_i32x4_add(wasm_i32x4_shuffle((A), (B), 0, 2, 4, 6), wasm_i32x4_shuffle((A), (B), 1, 3, 5, 7)); \
    v128_t t1 = wasm_i32x4_add(wasm_i32x4_shuffle((C), (D), 0, 2, 4, 6), wasm_i32x4_shuffle((C), (D), 1, 3, 5, 7)); \
    (OUT4) = wasm_i32x4_add(wasm_i32x4_shuffle(t0, t1, 0, 2, 4, 6), wasm_i32x4_shuffle(t0, t1, 1, 3, 5, 7)); \
} while (0)
        v128_t s0, s1;
        VC_WH4(d0, d1, d2, d3, s0);
        VC_WH4(d4, d5, d6, d7, s1);
#undef VC_WH4
        v128_t y0 = wasm_f32x4_add(
            wasm_f32x4_mul(wasm_f32x4_convert_i32x4(s0), wasm_f32x4_mul(wasm_v128_load(wsc + r), vxsc)),
            wasm_f32x4_mul(wasm_v128_load(wmn + r), vxsum));
        v128_t y1 = wasm_f32x4_add(
            wasm_f32x4_mul(wasm_f32x4_convert_i32x4(s1), wasm_f32x4_mul(wasm_v128_load(wsc + r + 4), vxsc)),
            wasm_f32x4_mul(wasm_v128_load(wmn + r + 4), vxsum));
        if (bias) {
            y0 = wasm_f32x4_add(y0, wasm_v128_load(bias + r));
            y1 = wasm_f32x4_add(y1, wasm_v128_load(bias + r + 4));
        }
        wasm_v128_store(out + r, y0);
        wasm_v128_store(out + r + 4, y1);
    }
#else
    int8_t xq[640];
    const float xsc = amax * (1.0f / 127.0f);
    const float inv = (xsc > 1e-12f) ? (1.0f / xsc) : 0.0f;
#if defined(VC_USE_NEON)
    float32x4_t vinv = vdupq_n_f32(inv);
    for (int i = 0; i < in_d; i += 16) {
        int32x4_t q0 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(x + i + 0),  vinv));
        int32x4_t q1 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(x + i + 4),  vinv));
        int32x4_t q2 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(x + i + 8),  vinv));
        int32x4_t q3 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(x + i + 12), vinv));
        int16x8_t p0 = vcombine_s16(vqmovn_s32(q0), vqmovn_s32(q1));
        int16x8_t p1 = vcombine_s16(vqmovn_s32(q2), vqmovn_s32(q3));
        vst1q_s8(xq + i, vcombine_s8(vqmovn_s16(p0), vqmovn_s16(p1)));
    }
#else
    for (int i = 0; i < in_d; i++) {
        float v = x[i] * inv;
        int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        if (iv > 127) iv = 127;
        if (iv < -127) iv = -127;
        xq[i] = (int8_t)iv;
    }
#endif

#if defined(VC_USE_DOTPROD)
    const uint8x16_t mask0f = vdupq_n_u8(0x0Fu);
    const uint8x8_t mask0f_8 = vdup_n_u8(0x0Fu);
    for (int r = 0; r < out_d; r += 8) {
        int32x4_t d0 = vdupq_n_s32(0), d1 = vdupq_n_s32(0), d2 = vdupq_n_s32(0), d3 = vdupq_n_s32(0);
        int32x4_t d4 = vdupq_n_s32(0), d5 = vdupq_n_s32(0), d6 = vdupq_n_s32(0), d7 = vdupq_n_s32(0);
        for (int b = 0; b < n_full; b++) {
            int8x16_t xlo = vld1q_s8(xq + (b << 5));
            int8x16_t xhi = vld1q_s8(xq + (b << 5) + 16);
            uint8x16_t p0 = vld1q_u8(wp + 0),  p1 = vld1q_u8(wp + 16);
            uint8x16_t p2 = vld1q_u8(wp + 32), p3 = vld1q_u8(wp + 48);
            uint8x16_t p4 = vld1q_u8(wp + 64), p5 = vld1q_u8(wp + 80);
            uint8x16_t p6 = vld1q_u8(wp + 96), p7 = vld1q_u8(wp + 112);
            d0 = vdotq_s32(d0, vreinterpretq_s8_u8(vandq_u8(p0, mask0f)), xlo);
            d1 = vdotq_s32(d1, vreinterpretq_s8_u8(vandq_u8(p1, mask0f)), xlo);
            d2 = vdotq_s32(d2, vreinterpretq_s8_u8(vandq_u8(p2, mask0f)), xlo);
            d3 = vdotq_s32(d3, vreinterpretq_s8_u8(vandq_u8(p3, mask0f)), xlo);
            d4 = vdotq_s32(d4, vreinterpretq_s8_u8(vandq_u8(p4, mask0f)), xlo);
            d5 = vdotq_s32(d5, vreinterpretq_s8_u8(vandq_u8(p5, mask0f)), xlo);
            d6 = vdotq_s32(d6, vreinterpretq_s8_u8(vandq_u8(p6, mask0f)), xlo);
            d7 = vdotq_s32(d7, vreinterpretq_s8_u8(vandq_u8(p7, mask0f)), xlo);
            d0 = vdotq_s32(d0, vreinterpretq_s8_u8(vshrq_n_u8(p0, 4)), xhi);
            d1 = vdotq_s32(d1, vreinterpretq_s8_u8(vshrq_n_u8(p1, 4)), xhi);
            d2 = vdotq_s32(d2, vreinterpretq_s8_u8(vshrq_n_u8(p2, 4)), xhi);
            d3 = vdotq_s32(d3, vreinterpretq_s8_u8(vshrq_n_u8(p3, 4)), xhi);
            d4 = vdotq_s32(d4, vreinterpretq_s8_u8(vshrq_n_u8(p4, 4)), xhi);
            d5 = vdotq_s32(d5, vreinterpretq_s8_u8(vshrq_n_u8(p5, 4)), xhi);
            d6 = vdotq_s32(d6, vreinterpretq_s8_u8(vshrq_n_u8(p6, 4)), xhi);
            d7 = vdotq_s32(d7, vreinterpretq_s8_u8(vshrq_n_u8(p7, 4)), xhi);
            wp += 128;
        }
        if (has_tail) {
            int8x16_t xt = vld1q_s8(xq + (n_full << 5));
#define VC_NQ4_TAIL(DR, OFF) do { \
    uint8x8_t p = vld1_u8(wp + (OFF)); \
    int8x16_t w16 = vreinterpretq_s8_u8(vcombine_u8(vand_u8(p, mask0f_8), vshr_n_u8(p, 4))); \
    (DR) = vdotq_s32((DR), w16, xt); \
} while (0)
            VC_NQ4_TAIL(d0, 0);  VC_NQ4_TAIL(d1, 8);  VC_NQ4_TAIL(d2, 16); VC_NQ4_TAIL(d3, 24);
            VC_NQ4_TAIL(d4, 32); VC_NQ4_TAIL(d5, 40); VC_NQ4_TAIL(d6, 48); VC_NQ4_TAIL(d7, 56);
#undef VC_NQ4_TAIL
            wp += 64;
        }
        int32x4_t s0 = vpaddq_s32(vpaddq_s32(d0, d1), vpaddq_s32(d2, d3));
        int32x4_t s1 = vpaddq_s32(vpaddq_s32(d4, d5), vpaddq_s32(d6, d7));
        float32x4_t y0 = vfmaq_n_f32(
            vmulq_f32(vcvtq_f32_s32(s0), vmulq_n_f32(vld1q_f32(wsc + r), xsc)),
            vld1q_f32(wmn + r), xsum);
        float32x4_t y1 = vfmaq_n_f32(
            vmulq_f32(vcvtq_f32_s32(s1), vmulq_n_f32(vld1q_f32(wsc + r + 4), xsc)),
            vld1q_f32(wmn + r + 4), xsum);
        if (bias) {
            y0 = vaddq_f32(y0, vld1q_f32(bias + r));
            y1 = vaddq_f32(y1, vld1q_f32(bias + r + 4));
        }
        vst1q_f32(out + r, y0);
        vst1q_f32(out + r + 4, y1);
    }
#elif defined(VC_USE_AVX2)
    const __m128i mask0f_128 = _mm_set1_epi8(0x0F);
    const __m256i ones16 = _mm256_set1_epi16(1);
    const __m128i ones16_128 = _mm_set1_epi16(1);
    for (int r = 0; r < out_d; r += 8) {
        __m256i d0 = _mm256_setzero_si256(), d1 = _mm256_setzero_si256();
        __m256i d2 = _mm256_setzero_si256(), d3 = _mm256_setzero_si256();
        __m256i d4 = _mm256_setzero_si256(), d5 = _mm256_setzero_si256();
        __m256i d6 = _mm256_setzero_si256(), d7 = _mm256_setzero_si256();
        for (int b = 0; b < n_full; b++) {
            __m256i xv = _mm256_loadu_si256((const __m256i *)(xq + (b << 5)));
#define VC_AQ4_ROW(DR, OFF) do { \
    __m128i p = _mm_loadu_si128((const __m128i *)(wp + (OFF))); \
    __m128i lo = _mm_and_si128(p, mask0f_128); \
    __m128i hi = _mm_and_si128(_mm_srli_epi16(p, 4), mask0f_128); \
    __m256i w256 = _mm256_inserti128_si256(_mm256_castsi128_si256(lo), hi, 1); \
    __m256i prod = _mm256_maddubs_epi16(w256, xv); \
    (DR) = _mm256_add_epi32((DR), _mm256_madd_epi16(prod, ones16)); \
} while (0)
            VC_AQ4_ROW(d0, 0);   VC_AQ4_ROW(d1, 16);  VC_AQ4_ROW(d2, 32);  VC_AQ4_ROW(d3, 48);
            VC_AQ4_ROW(d4, 64);  VC_AQ4_ROW(d5, 80);  VC_AQ4_ROW(d6, 96);  VC_AQ4_ROW(d7, 112);
#undef VC_AQ4_ROW
            wp += 128;
        }
        if (has_tail) {
            __m128i xt = _mm_loadu_si128((const __m128i *)(xq + (n_full << 5)));
            __m128i z128 = _mm_setzero_si128();
#define VC_AQ4_TAIL(DR, OFF) do { \
    __m128i p = _mm_loadl_epi64((const __m128i *)(wp + (OFF))); \
    __m128i lo = _mm_and_si128(p, mask0f_128); \
    __m128i hi = _mm_and_si128(_mm_srli_epi16(p, 4), mask0f_128); \
    __m128i w128 = _mm_unpacklo_epi64(lo, hi); \
    __m128i p32 = _mm_madd_epi16(_mm_maddubs_epi16(w128, xt), ones16_128); \
    (DR) = _mm256_add_epi32((DR), _mm256_inserti128_si256(_mm256_castsi128_si256(p32), z128, 1)); \
} while (0)
            VC_AQ4_TAIL(d0, 0);  VC_AQ4_TAIL(d1, 8);  VC_AQ4_TAIL(d2, 16); VC_AQ4_TAIL(d3, 24);
            VC_AQ4_TAIL(d4, 32); VC_AQ4_TAIL(d5, 40); VC_AQ4_TAIL(d6, 48); VC_AQ4_TAIL(d7, 56);
#undef VC_AQ4_TAIL
            wp += 64;
        }
#define VC_AHSUM(V, DST) do { \
    __m128i s = _mm_add_epi32(_mm256_castsi256_si128(V), _mm256_extracti128_si256(V, 1)); \
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E)); \
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1)); \
    (DST) = _mm_cvtsi128_si32(s); \
} while (0)
        /* Audio Matrix modification: avoid shadowing the destination with VC_AHSUM's local s. */
        int32_t sums[8];
        VC_AHSUM(d0, sums[0]); VC_AHSUM(d1, sums[1]); VC_AHSUM(d2, sums[2]); VC_AHSUM(d3, sums[3]);
        VC_AHSUM(d4, sums[4]); VC_AHSUM(d5, sums[5]); VC_AHSUM(d6, sums[6]); VC_AHSUM(d7, sums[7]);
#undef VC_AHSUM
        for (int rr = 0; rr < 8; rr++) {
            out[r + rr] = (bias ? bias[r + rr] : 0.0f) + (float)sums[rr] * (wsc[r + rr] * xsc) + wmn[r + rr] * xsum;
        }
    }
#else
    for (int r = 0; r < out_d; r += 8) {
        int32_t d[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (int b = 0; b < n_full; b++) {
            const int8_t *xb = xq + (b << 5);
            for (int rr = 0; rr < 8; rr++) {
                const uint8_t *rowp = wp + rr * 16;
                int32_t acc = d[rr];
                for (int j = 0; j < 16; j++) {
                    uint8_t bv = rowp[j];
                    acc += (int32_t)(bv & 0x0Fu) * (int32_t)xb[j]
                         + (int32_t)(bv >> 4)    * (int32_t)xb[j + 16];
                }
                d[rr] = acc;
            }
            wp += 128;
        }
        if (has_tail) {
            const int8_t *xb = xq + (n_full << 5);
            for (int rr = 0; rr < 8; rr++) {
                const uint8_t *rowp = wp + rr * 8;
                int32_t acc = d[rr];
                for (int j = 0; j < 8; j++) {
                    uint8_t bv = rowp[j];
                    acc += (int32_t)(bv & 0x0Fu) * (int32_t)xb[j]
                         + (int32_t)(bv >> 4)    * (int32_t)xb[j + 8];
                }
                d[rr] = acc;
            }
            wp += 64;
        }
        for (int rr = 0; rr < 8; rr++) {
            out[r + rr] = (bias ? bias[r + rr] : 0.0f) + (float)d[rr] * (wsc[r + rr] * xsc) + wmn[r + rr] * xsum;
        }
    }
#endif
#endif
}

/* --- 4-Stream Row-Major Dual-Accumulator SIMD GEMV (Asym Per-Row Q8 & FP16) --- */

static VC_NOINLINE void vc_gemv_q8_0(
    const vc_mat_t *m, const float *x, const float *bias, float *out
) {
    const int out_d = m->out_dim;
    const int in_d = m->in_dim;
    const int in_pad = m->in_pad;
    const int8_t *wq_all = (const int8_t *)m->q;
    const float *wsc = m->sc;
    const float *wsum = m->row_sum;

#if defined(VC_USE_NEON)
    float32x4_t vmin0 = vld1q_f32(x), vmax0 = vmin0;
    float32x4_t vmin1 = vld1q_f32(x + 4), vmax1 = vmin1;
    for (int i = 8; i < in_d; i += 8) {
        float32x4_t v0 = vld1q_f32(x + i), v1 = vld1q_f32(x + i + 4);
        vmin0 = vminq_f32(vmin0, v0); vmax0 = vmaxq_f32(vmax0, v0);
        vmin1 = vminq_f32(vmin1, v1); vmax1 = vmaxq_f32(vmax1, v1);
    }
    const float xmin = vminvq_f32(vminq_f32(vmin0, vmin1));
    const float xmax = vmaxvq_f32(vmaxq_f32(vmax0, vmax1));
#elif defined(VC_USE_WASM_SIMD)
    v128_t vmin0 = wasm_v128_load(x), vmax0 = vmin0;
    for (int i = 4; i < in_d; i += 4) {
        v128_t v0 = wasm_v128_load(x + i);
        vmin0 = wasm_f32x4_min(vmin0, v0);
        vmax0 = wasm_f32x4_max(vmax0, v0);
    }
    float mn0 = wasm_f32x4_extract_lane(vmin0, 0), mn1 = wasm_f32x4_extract_lane(vmin0, 1);
    float mn2 = wasm_f32x4_extract_lane(vmin0, 2), mn3 = wasm_f32x4_extract_lane(vmin0, 3);
    float mx0 = wasm_f32x4_extract_lane(vmax0, 0), mx1 = wasm_f32x4_extract_lane(vmax0, 1);
    float mx2 = wasm_f32x4_extract_lane(vmax0, 2), mx3 = wasm_f32x4_extract_lane(vmax0, 3);
    float xmin = (mn0 < mn1 ? mn0 : mn1); float xmin2 = (mn2 < mn3 ? mn2 : mn3); if (xmin2 < xmin) xmin = xmin2;
    float xmax = (mx0 > mx1 ? mx0 : mx1); float xmax2 = (mx2 > mx3 ? mx2 : mx3); if (xmax2 > xmax) xmax = xmax2;
#else
    float xmin = x[0], xmax = x[0];
    for (int i = 1; i < in_d; i++) {
        float v = x[i];
        if (v < xmin) xmin = v;
        if (v > xmax) xmax = v;
    }
#endif
    const float xmid = 0.5f * (xmin + xmax);
#if defined(VC_USE_WASM_SIMD) || defined(VC_USE_AVX2)
    int16_t xq16[640];
    const float xsc = (xmax - xmin) * (1.0f / 32766.0f);
    const float inv = (xsc > 1e-12f) ? (1.0f / xsc) : 0.0f;
#if defined(VC_USE_WASM_SIMD)
    v128_t vmid = wasm_f32x4_splat(xmid), vinv = wasm_f32x4_splat(inv);
    v128_t vmin_q = wasm_f32x4_splat(-16383.0f), vmax_q = wasm_f32x4_splat(16383.0f);
    int i = 0;
    for (; i + 7 < in_d; i += 8) {
        v128_t f0 = wasm_f32x4_max(wasm_f32x4_min(wasm_f32x4_mul(wasm_f32x4_sub(wasm_v128_load(x + i),     vmid), vinv), vmax_q), vmin_q);
        v128_t f1 = wasm_f32x4_max(wasm_f32x4_min(wasm_f32x4_mul(wasm_f32x4_sub(wasm_v128_load(x + i + 4), vmid), vinv), vmax_q), vmin_q);
        v128_t q0 = wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(f0));
        v128_t q1 = wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(f1));
        wasm_v128_store(xq16 + i, wasm_i16x8_narrow_i32x4(q0, q1));
    }
    for (; i < in_pad; i++) xq16[i] = 0;
#else
    for (int i = 0; i < in_d; i++) {
        float v = (x[i] - xmid) * inv;
        int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        if (iv > 16383) iv = 16383;
        if (iv < -16383) iv = -16383;
        xq16[i] = (int16_t)iv;
    }
    for (int i = in_d; i < in_pad; i++) xq16[i] = 0;
#endif
#else
    int8_t xq[640];
    const float xsc = (xmax - xmin) * (1.0f / 254.0f);
    const float inv = (xsc > 1e-12f) ? (1.0f / xsc) : 0.0f;
#if defined(VC_USE_NEON)
    float32x4_t vmid = vdupq_n_f32(xmid);
    float32x4_t vinv = vdupq_n_f32(inv);
    int i = 0;
    for (; i + 15 < in_d; i += 16) {
        int32x4_t q0 = vcvtnq_s32_f32(vmulq_f32(vsubq_f32(vld1q_f32(x + i + 0),  vmid), vinv));
        int32x4_t q1 = vcvtnq_s32_f32(vmulq_f32(vsubq_f32(vld1q_f32(x + i + 4),  vmid), vinv));
        int32x4_t q2 = vcvtnq_s32_f32(vmulq_f32(vsubq_f32(vld1q_f32(x + i + 8),  vmid), vinv));
        int32x4_t q3 = vcvtnq_s32_f32(vmulq_f32(vsubq_f32(vld1q_f32(x + i + 12), vmid), vinv));
        int16x8_t p0 = vcombine_s16(vqmovn_s32(q0), vqmovn_s32(q1));
        int16x8_t p1 = vcombine_s16(vqmovn_s32(q2), vqmovn_s32(q3));
        vst1q_s8(xq + i, vcombine_s8(vqmovn_s16(p0), vqmovn_s16(p1)));
    }
    for (; i < in_d; i++) {
        float v = (x[i] - xmid) * inv;
        int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        if (iv > 127) iv = 127;
        if (iv < -127) iv = -127;
        xq[i] = (int8_t)iv;
    }
    for (int k = in_d; k < in_pad; k++) xq[k] = 0;
#else
    for (int i = 0; i < in_d; i++) {
        float v = (x[i] - xmid) * inv;
        int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        if (iv > 127) iv = 127;
        if (iv < -127) iv = -127;
        xq[i] = (int8_t)iv;
    }
    for (int k = in_d; k < in_pad; k++) xq[k] = 0;
#endif
#endif

#if defined(VC_USE_DOTPROD)
    if (in_pad == 224) {
        const int8x16_t x0  = vld1q_s8(xq + 0),   x1  = vld1q_s8(xq + 16);
        const int8x16_t x2  = vld1q_s8(xq + 32),  x3  = vld1q_s8(xq + 48);
        const int8x16_t x4  = vld1q_s8(xq + 64),  x5  = vld1q_s8(xq + 80);
        const int8x16_t x6  = vld1q_s8(xq + 96),  x7  = vld1q_s8(xq + 112);
        const int8x16_t x8  = vld1q_s8(xq + 128), x9  = vld1q_s8(xq + 144);
        const int8x16_t x10 = vld1q_s8(xq + 160), x11 = vld1q_s8(xq + 176);
        const int8x16_t x12 = vld1q_s8(xq + 192), x13 = vld1q_s8(xq + 208);
        for (int r = 0; r < out_d; r += 4) {
            const int8_t *w0 = wq_all + (size_t)(r + 0) * 224u;
            const int8_t *w1 = wq_all + (size_t)(r + 1) * 224u;
            const int8_t *w2 = wq_all + (size_t)(r + 2) * 224u;
            const int8_t *w3 = wq_all + (size_t)(r + 3) * 224u;
            int32x4_t d0 = vdupq_n_s32(0), d1 = vdupq_n_s32(0), d2 = vdupq_n_s32(0), d3 = vdupq_n_s32(0);
            int32x4_t e0 = vdupq_n_s32(0), e1 = vdupq_n_s32(0), e2 = vdupq_n_s32(0), e3 = vdupq_n_s32(0);
#define VC_STEP224(O, XA, XB) do { \
    int8x16x2_t v0 = vld1q_s8_x2(w0 + (O)); \
    int8x16x2_t v1 = vld1q_s8_x2(w1 + (O)); \
    int8x16x2_t v2 = vld1q_s8_x2(w2 + (O)); \
    int8x16x2_t v3 = vld1q_s8_x2(w3 + (O)); \
    d0 = vdotq_s32(d0, v0.val[0], (XA)); e0 = vdotq_s32(e0, v0.val[1], (XB)); \
    d1 = vdotq_s32(d1, v1.val[0], (XA)); e1 = vdotq_s32(e1, v1.val[1], (XB)); \
    d2 = vdotq_s32(d2, v2.val[0], (XA)); e2 = vdotq_s32(e2, v2.val[1], (XB)); \
    d3 = vdotq_s32(d3, v3.val[0], (XA)); e3 = vdotq_s32(e3, v3.val[1], (XB)); \
} while (0)
            VC_STEP224(0,   x0,  x1);
            VC_STEP224(32,  x2,  x3);
            VC_STEP224(64,  x4,  x5);
            VC_STEP224(96,  x6,  x7);
            VC_STEP224(128, x8,  x9);
            VC_STEP224(160, x10, x11);
            VC_STEP224(192, x12, x13);
#undef VC_STEP224
            d0 = vaddq_s32(d0, e0); d1 = vaddq_s32(d1, e1);
            d2 = vaddq_s32(d2, e2); d3 = vaddq_s32(d3, e3);
            int32x4_t sum4 = vpaddq_s32(vpaddq_s32(d0, d1), vpaddq_s32(d2, d3));
            float32x4_t res = vmulq_f32(vcvtq_f32_s32(sum4), vmulq_n_f32(vld1q_f32(wsc + r), xsc));
            res = vfmaq_n_f32(res, vld1q_f32(wsum + r), xmid);
            if (bias) res = vaddq_f32(res, vld1q_f32(bias + r));
            vst1q_f32(out + r, res);
        }
        return;
    }
#endif

    for (int r = 0; r < out_d; r += 4) {
        const int8_t *w0 = wq_all + (size_t)(r + 0) * in_pad;
        const int8_t *w1 = wq_all + (size_t)(r + 1) * in_pad;
        const int8_t *w2 = wq_all + (size_t)(r + 2) * in_pad;
        const int8_t *w3 = wq_all + (size_t)(r + 3) * in_pad;
#if defined(VC_USE_DOTPROD)
        int32x4_t d0 = vdupq_n_s32(0), d1 = vdupq_n_s32(0), d2 = vdupq_n_s32(0), d3 = vdupq_n_s32(0);
        int32x4_t e0 = vdupq_n_s32(0), e1 = vdupq_n_s32(0), e2 = vdupq_n_s32(0), e3 = vdupq_n_s32(0);
        for (int off = 0; off < in_pad; off += 32) {
            int8x16x2_t xv = vld1q_s8_x2(xq + off);
            int8x16x2_t v0 = vld1q_s8_x2(w0 + off);
            int8x16x2_t v1 = vld1q_s8_x2(w1 + off);
            int8x16x2_t v2 = vld1q_s8_x2(w2 + off);
            int8x16x2_t v3 = vld1q_s8_x2(w3 + off);
            d0 = vdotq_s32(d0, v0.val[0], xv.val[0]); e0 = vdotq_s32(e0, v0.val[1], xv.val[1]);
            d1 = vdotq_s32(d1, v1.val[0], xv.val[0]); e1 = vdotq_s32(e1, v1.val[1], xv.val[1]);
            d2 = vdotq_s32(d2, v2.val[0], xv.val[0]); e2 = vdotq_s32(e2, v2.val[1], xv.val[1]);
            d3 = vdotq_s32(d3, v3.val[0], xv.val[0]); e3 = vdotq_s32(e3, v3.val[1], xv.val[1]);
        }
        d0 = vaddq_s32(d0, e0); d1 = vaddq_s32(d1, e1);
        d2 = vaddq_s32(d2, e2); d3 = vaddq_s32(d3, e3);
        int32x4_t sum4 = vpaddq_s32(vpaddq_s32(d0, d1), vpaddq_s32(d2, d3));
        float32x4_t res = vmulq_f32(vcvtq_f32_s32(sum4), vmulq_n_f32(vld1q_f32(wsc + r), xsc));
        res = vfmaq_n_f32(res, vld1q_f32(wsum + r), xmid);
        if (bias) res = vaddq_f32(res, vld1q_f32(bias + r));
        vst1q_f32(out + r, res);
#elif defined(VC_USE_WASM_SIMD)
        v128_t d0 = wasm_i32x4_splat(0), d1 = wasm_i32x4_splat(0);
        v128_t d2 = wasm_i32x4_splat(0), d3 = wasm_i32x4_splat(0);
        for (int off = 0; off < in_pad; off += 16) {
            v128_t x0 = wasm_v128_load(xq16 + off + 0);
            v128_t x1 = wasm_v128_load(xq16 + off + 8);
            v128_t wb;
            wb = wasm_v128_load(w0 + off);
            d0 = wasm_i32x4_add(d0, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                   wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
            wb = wasm_v128_load(w1 + off);
            d1 = wasm_i32x4_add(d1, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                   wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
            wb = wasm_v128_load(w2 + off);
            d2 = wasm_i32x4_add(d2, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                   wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
            wb = wasm_v128_load(w3 + off);
            d3 = wasm_i32x4_add(d3, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                   wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
        }
        v128_t t0 = wasm_i32x4_add(wasm_i32x4_shuffle(d0, d1, 0, 2, 4, 6), wasm_i32x4_shuffle(d0, d1, 1, 3, 5, 7));
        v128_t t1 = wasm_i32x4_add(wasm_i32x4_shuffle(d2, d3, 0, 2, 4, 6), wasm_i32x4_shuffle(d2, d3, 1, 3, 5, 7));
        v128_t sum4 = wasm_i32x4_add(wasm_i32x4_shuffle(t0, t1, 0, 2, 4, 6), wasm_i32x4_shuffle(t0, t1, 1, 3, 5, 7));
        v128_t res = wasm_f32x4_mul(wasm_f32x4_convert_i32x4(sum4),
                                    wasm_f32x4_mul(wasm_v128_load(wsc + r), wasm_f32x4_splat(xsc)));
        res = wasm_f32x4_add(res, wasm_f32x4_mul(wasm_v128_load(wsum + r), wasm_f32x4_splat(xmid)));
        if (bias) res = wasm_f32x4_add(res, wasm_v128_load(bias + r));
        wasm_v128_store(out + r, res);
#elif defined(VC_USE_AVX2)
        __m256i d0 = _mm256_setzero_si256(), d1 = _mm256_setzero_si256();
        __m256i d2 = _mm256_setzero_si256(), d3 = _mm256_setzero_si256();
        for (int off = 0; off < in_pad; off += 32) {
            __m256i xv0 = _mm256_loadu_si256((const __m256i *)(xq16 + off));
            __m256i xv1 = _mm256_loadu_si256((const __m256i *)(xq16 + off + 16));
            d0 = _mm256_add_epi32(d0, _mm256_add_epi32(_mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w0 + off))), xv0),
                                                       _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w0 + off + 16))), xv1)));
            d1 = _mm256_add_epi32(d1, _mm256_add_epi32(_mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w1 + off))), xv0),
                                                       _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w1 + off + 16))), xv1)));
            d2 = _mm256_add_epi32(d2, _mm256_add_epi32(_mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w2 + off))), xv0),
                                                       _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w2 + off + 16))), xv1)));
            d3 = _mm256_add_epi32(d3, _mm256_add_epi32(_mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w3 + off))), xv0),
                                                       _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w3 + off + 16))), xv1)));
        }
#define VC_HSUMI(v, dst) do { \
    __m128i s = _mm_add_epi32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1)); \
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E)); \
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1)); \
    dst = _mm_cvtsi128_si32(s); \
} while (0)
        int32_t s0, s1, s2, s3;
        VC_HSUMI(d0, s0); VC_HSUMI(d1, s1); VC_HSUMI(d2, s2); VC_HSUMI(d3, s3);
#undef VC_HSUMI
        __m128 res = _mm_mul_ps(_mm_cvtepi32_ps(_mm_set_epi32(s3, s2, s1, s0)),
                                _mm_mul_ps(_mm_loadu_ps(wsc + r), _mm_set1_ps(xsc)));
#if defined(__FMA__)
        res = _mm_fmadd_ps(_mm_loadu_ps(wsum + r), _mm_set1_ps(xmid), res);
#else
        res = _mm_add_ps(_mm_mul_ps(_mm_loadu_ps(wsum + r), _mm_set1_ps(xmid)), res);
#endif
        if (bias) res = _mm_add_ps(res, _mm_loadu_ps(bias + r));
        _mm_storeu_ps(out + r, res);
#else
        int32_t d0 = 0, d1 = 0, d2 = 0, d3 = 0;
        for (int off = 0; off < in_d; off++) {
            int32_t xv = xq[off];
            d0 += (int32_t)w0[off] * xv;
            d1 += (int32_t)w1[off] * xv;
            d2 += (int32_t)w2[off] * xv;
            d3 += (int32_t)w3[off] * xv;
        }
        out[r + 0] = (bias ? bias[r + 0] : 0.0f) + (float)d0 * (wsc[r + 0] * xsc) + wsum[r + 0] * xmid;
        out[r + 1] = (bias ? bias[r + 1] : 0.0f) + (float)d1 * (wsc[r + 1] * xsc) + wsum[r + 1] * xmid;
        out[r + 2] = (bias ? bias[r + 2] : 0.0f) + (float)d2 * (wsc[r + 2] * xsc) + wsum[r + 2] * xmid;
        out[r + 3] = (bias ? bias[r + 3] : 0.0f) + (float)d3 * (wsc[r + 3] * xsc) + wsum[r + 3] * xmid;
#endif
    }
}

static VC_NOINLINE void vc_gemv_fp16(
    const vc_mat_t *m, const float *x, const float *bias, float *out
) {
    const int out_d = m->out_dim;
    const int in_d = m->in_dim;
    const uint16_t *wh_all = (const uint16_t *)m->q;

#if defined(VC_USE_FP16_NEON)
    for (int r = 0; r < out_d; r += 4) {
        const uint16_t *w0 = wh_all + (size_t)(r + 0) * in_d;
        const uint16_t *w1 = wh_all + (size_t)(r + 1) * in_d;
        const uint16_t *w2 = wh_all + (size_t)(r + 2) * in_d;
        const uint16_t *w3 = wh_all + (size_t)(r + 3) * in_d;
        float32x4_t a00 = vdupq_n_f32(0.0f), a01 = vdupq_n_f32(0.0f);
        float32x4_t a10 = vdupq_n_f32(0.0f), a11 = vdupq_n_f32(0.0f);
        float32x4_t a20 = vdupq_n_f32(0.0f), a21 = vdupq_n_f32(0.0f);
        float32x4_t a30 = vdupq_n_f32(0.0f), a31 = vdupq_n_f32(0.0f);
        for (int j = 0; j < in_d; j += 8) {
            float32x4_t xv0 = vld1q_f32(x + j);
            float32x4_t xv1 = vld1q_f32(x + j + 4);
            float16x8_t h0 = vreinterpretq_f16_u16(vld1q_u16(w0 + j));
            float16x8_t h1 = vreinterpretq_f16_u16(vld1q_u16(w1 + j));
            float16x8_t h2 = vreinterpretq_f16_u16(vld1q_u16(w2 + j));
            float16x8_t h3 = vreinterpretq_f16_u16(vld1q_u16(w3 + j));
            a00 = vfmaq_f32(a00, vcvt_f32_f16(vget_low_f16(h0)), xv0);
            a01 = vfmaq_f32(a01, vcvt_f32_f16(vget_high_f16(h0)), xv1);
            a10 = vfmaq_f32(a10, vcvt_f32_f16(vget_low_f16(h1)), xv0);
            a11 = vfmaq_f32(a11, vcvt_f32_f16(vget_high_f16(h1)), xv1);
            a20 = vfmaq_f32(a20, vcvt_f32_f16(vget_low_f16(h2)), xv0);
            a21 = vfmaq_f32(a21, vcvt_f32_f16(vget_high_f16(h2)), xv1);
            a30 = vfmaq_f32(a30, vcvt_f32_f16(vget_low_f16(h3)), xv0);
            a31 = vfmaq_f32(a31, vcvt_f32_f16(vget_high_f16(h3)), xv1);
        }
        float32x4_t sum4 = vpaddq_f32(
            vpaddq_f32(vaddq_f32(a00, a01), vaddq_f32(a10, a11)),
            vpaddq_f32(vaddq_f32(a20, a21), vaddq_f32(a30, a31))
        );
        if (bias) sum4 = vaddq_f32(sum4, vld1q_f32(bias + r));
        vst1q_f32(out + r, sum4);
    }
#elif defined(VC_USE_AVX2) && defined(VC_USE_F16C)
    for (int r = 0; r < out_d; r += 4) {
        const uint16_t *w0 = wh_all + (size_t)(r + 0) * in_d;
        const uint16_t *w1 = wh_all + (size_t)(r + 1) * in_d;
        const uint16_t *w2 = wh_all + (size_t)(r + 2) * in_d;
        const uint16_t *w3 = wh_all + (size_t)(r + 3) * in_d;
        __m256 a0 = _mm256_setzero_ps(), a1 = _mm256_setzero_ps();
        __m256 a2 = _mm256_setzero_ps(), a3 = _mm256_setzero_ps();
        for (int j = 0; j < in_d; j += 8) {
            __m256 xv = _mm256_loadu_ps(x + j);
            __m256 f0 = _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(w0 + j)));
            __m256 f1 = _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(w1 + j)));
            __m256 f2 = _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(w2 + j)));
            __m256 f3 = _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(w3 + j)));
#if defined(__FMA__)
            a0 = _mm256_fmadd_ps(f0, xv, a0);
            a1 = _mm256_fmadd_ps(f1, xv, a1);
            a2 = _mm256_fmadd_ps(f2, xv, a2);
            a3 = _mm256_fmadd_ps(f3, xv, a3);
#else
            a0 = _mm256_add_ps(_mm256_mul_ps(f0, xv), a0);
            a1 = _mm256_add_ps(_mm256_mul_ps(f1, xv), a1);
            a2 = _mm256_add_ps(_mm256_mul_ps(f2, xv), a2);
            a3 = _mm256_add_ps(_mm256_mul_ps(f3, xv), a3);
#endif
        }
#define VC_HSUM256(v, dst_f) do { \
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1)); \
    s = _mm_add_ps(s, _mm_movehl_ps(s, s)); \
    s = _mm_add_ss(s, _mm_shuffle_ps(s, s, 1)); \
    (dst_f) = _mm_cvtss_f32(s); \
} while (0)
        float s0, s1, s2, s3;
        VC_HSUM256(a0, s0); VC_HSUM256(a1, s1); VC_HSUM256(a2, s2); VC_HSUM256(a3, s3);
        out[r + 0] = (bias ? bias[r + 0] : 0.0f) + s0;
        out[r + 1] = (bias ? bias[r + 1] : 0.0f) + s1;
        out[r + 2] = (bias ? bias[r + 2] : 0.0f) + s2;
        out[r + 3] = (bias ? bias[r + 3] : 0.0f) + s3;
#undef VC_HSUM256
    }
#else
    for (int r = 0; r < out_d; r += 4) {
        const uint16_t *w0 = wh_all + (size_t)(r + 0) * in_d;
        const uint16_t *w1 = wh_all + (size_t)(r + 1) * in_d;
        const uint16_t *w2 = wh_all + (size_t)(r + 2) * in_d;
        const uint16_t *w3 = wh_all + (size_t)(r + 3) * in_d;
        float a0 = bias ? bias[r + 0] : 0.0f;
        float a1 = bias ? bias[r + 1] : 0.0f;
        float a2 = bias ? bias[r + 2] : 0.0f;
        float a3 = bias ? bias[r + 3] : 0.0f;
        for (int j = 0; j < in_d; j++) {
            float xv = x[j];
            a0 += vc_f16_to_f32(w0[j]) * xv;
            a1 += vc_f16_to_f32(w1[j]) * xv;
            a2 += vc_f16_to_f32(w2[j]) * xv;
            a3 += vc_f16_to_f32(w3[j]) * xv;
        }
        out[r + 0] = a0; out[r + 1] = a1; out[r + 2] = a2; out[r + 3] = a3;
    }
#endif
}

static inline void vc_gemv(
    const vc_mat_t *m, const float *x, const float *bias, float *out
) {
    if (m->dtype == VC_DTYPE_Q4_0) {
        vc_gemv_q4_0(m, x, bias, out);
    } else if (m->dtype == VC_DTYPE_Q8_0) {
        vc_gemv_q8_0(m, x, bias, out);
    } else {
        vc_gemv_fp16(m, x, bias, out);
    }
}

/* --- Fast Contiguous SIMD Norms & Stem Convolutions --- */

static VC_NOINLINE void vc_layernorm(float *x, const float *w, const float *b, int n, float eps) {
#if defined(VC_USE_NEON)
    float32x4_t s0 = vdupq_n_f32(0.0f), s1 = vdupq_n_f32(0.0f);
    for (int i = 0; i < n; i += 8) {
        s0 = vaddq_f32(s0, vld1q_f32(x + i));
        s1 = vaddq_f32(s1, vld1q_f32(x + i + 4));
    }
    float mean = vaddvq_f32(vaddq_f32(s0, s1)) / (float)n;
    float32x4_t vmean = vdupq_n_f32(mean);
    float32x4_t v0 = vdupq_n_f32(0.0f), v1 = vdupq_n_f32(0.0f);
    for (int i = 0; i < n; i += 8) {
        float32x4_t d0 = vsubq_f32(vld1q_f32(x + i), vmean);
        float32x4_t d1 = vsubq_f32(vld1q_f32(x + i + 4), vmean);
        v0 = vfmaq_f32(v0, d0, d0);
        v1 = vfmaq_f32(v1, d1, d1);
    }
    float inv = 1.0f / vc_sqrtf(vaddvq_f32(vaddq_f32(v0, v1)) / (float)n + eps);
    float32x4_t vinv = vdupq_n_f32(inv);
    for (int i = 0; i < n; i += 8) {
        float32x4_t d0 = vmulq_f32(vsubq_f32(vld1q_f32(x + i), vmean), vinv);
        float32x4_t d1 = vmulq_f32(vsubq_f32(vld1q_f32(x + i + 4), vmean), vinv);
        vst1q_f32(x + i,     vfmaq_f32(vld1q_f32(b + i),     d0, vld1q_f32(w + i)));
        vst1q_f32(x + i + 4, vfmaq_f32(vld1q_f32(b + i + 4), d1, vld1q_f32(w + i + 4)));
    }
#elif defined(VC_USE_WASM_SIMD)
    v128_t s0 = wasm_f32x4_splat(0.0f), s1 = wasm_f32x4_splat(0.0f);
    for (int i = 0; i < n; i += 8) {
        s0 = wasm_f32x4_add(s0, wasm_v128_load(x + i));
        s1 = wasm_f32x4_add(s1, wasm_v128_load(x + i + 4));
    }
    v128_t st = wasm_f32x4_add(s0, s1);
    float mean = (wasm_f32x4_extract_lane(st, 0) + wasm_f32x4_extract_lane(st, 1) +
                  wasm_f32x4_extract_lane(st, 2) + wasm_f32x4_extract_lane(st, 3)) / (float)n;
    v128_t vmean = wasm_f32x4_splat(mean);
    v128_t v0 = wasm_f32x4_splat(0.0f), v1 = wasm_f32x4_splat(0.0f);
    for (int i = 0; i < n; i += 8) {
        v128_t d0 = wasm_f32x4_sub(wasm_v128_load(x + i), vmean);
        v128_t d1 = wasm_f32x4_sub(wasm_v128_load(x + i + 4), vmean);
        v0 = wasm_f32x4_add(v0, wasm_f32x4_mul(d0, d0));
        v1 = wasm_f32x4_add(v1, wasm_f32x4_mul(d1, d1));
    }
    v128_t vt = wasm_f32x4_add(v0, v1);
    float var = (wasm_f32x4_extract_lane(vt, 0) + wasm_f32x4_extract_lane(vt, 1) +
                 wasm_f32x4_extract_lane(vt, 2) + wasm_f32x4_extract_lane(vt, 3)) / (float)n;
    v128_t vinv = wasm_f32x4_splat(1.0f / vc_sqrtf(var + eps));
    for (int i = 0; i < n; i += 8) {
        v128_t d0 = wasm_f32x4_mul(wasm_f32x4_sub(wasm_v128_load(x + i), vmean), vinv);
        v128_t d1 = wasm_f32x4_mul(wasm_f32x4_sub(wasm_v128_load(x + i + 4), vmean), vinv);
        wasm_v128_store(x + i,     wasm_f32x4_add(wasm_v128_load(b + i),     wasm_f32x4_mul(d0, wasm_v128_load(w + i))));
        wasm_v128_store(x + i + 4, wasm_f32x4_add(wasm_v128_load(b + i + 4), wasm_f32x4_mul(d1, wasm_v128_load(w + i + 4))));
    }
#else
    float sum = 0.0f;
    for (int i = 0; i < n; i++) sum += x[i];
    float mean = sum / (float)n;
    float var = 0.0f;
    for (int i = 0; i < n; i++) {
        float d = x[i] - mean;
        var += d * d;
    }
    float inv = 1.0f / vc_sqrtf(var / (float)n + eps);
    for (int i = 0; i < n; i++) x[i] = (x[i] - mean) * inv * w[i] + b[i];
#endif
}

/* Two-pass contiguous SIMD GroupNorm(8) on [L, C] (C in {32,48,64}) + SIMD GELU */
static VC_NOINLINE void vc_groupnorm_gelu_lc(float *x, const float *w, const float *b, int L, int C, int groups) {
    const int cpg = C / groups;
    const float inv_elems = 1.0f / (float)(cpg * L);
    float gmean[8] = {0}, gvar[8] = {0};

#if defined(VC_USE_NEON)
    if (cpg == 4) {
        float32x4_t vs[8], vv[8];
        for (int g = 0; g < 8; g++) { vs[g] = vdupq_n_f32(0.0f); vv[g] = vdupq_n_f32(0.0f); }
        for (int l = 0; l < L; l++) {
            const float *row = x + l * 32;
            for (int g = 0; g < 8; g++) vs[g] = vaddq_f32(vs[g], vld1q_f32(row + g * 4));
        }
        float32x4_t vm[8];
        for (int g = 0; g < 8; g++) { gmean[g] = vaddvq_f32(vs[g]) * inv_elems; vm[g] = vdupq_n_f32(gmean[g]); }
        for (int l = 0; l < L; l++) {
            const float *row = x + l * 32;
            for (int g = 0; g < 8; g++) {
                float32x4_t d = vsubq_f32(vld1q_f32(row + g * 4), vm[g]);
                vv[g] = vfmaq_f32(vv[g], d, d);
            }
        }
        for (int g = 0; g < 8; g++) gvar[g] = vaddvq_f32(vv[g]) * inv_elems;
    } else if (cpg == 8) {
        float32x4_t vs[8], vv[8];
        for (int g = 0; g < 8; g++) { vs[g] = vdupq_n_f32(0.0f); vv[g] = vdupq_n_f32(0.0f); }
        for (int l = 0; l < L; l++) {
            const float *row = x + l * 64;
            for (int g = 0; g < 8; g++) {
                vs[g] = vaddq_f32(vs[g], vaddq_f32(vld1q_f32(row + g * 8), vld1q_f32(row + g * 8 + 4)));
            }
        }
        float32x4_t vm[8];
        for (int g = 0; g < 8; g++) { gmean[g] = vaddvq_f32(vs[g]) * inv_elems; vm[g] = vdupq_n_f32(gmean[g]); }
        for (int l = 0; l < L; l++) {
            const float *row = x + l * 64;
            for (int g = 0; g < 8; g++) {
                float32x4_t d0 = vsubq_f32(vld1q_f32(row + g * 8), vm[g]);
                float32x4_t d1 = vsubq_f32(vld1q_f32(row + g * 8 + 4), vm[g]);
                vv[g] = vfmaq_f32(vfmaq_f32(vv[g], d0, d0), d1, d1);
            }
        }
        for (int g = 0; g < 8; g++) gvar[g] = vaddvq_f32(vv[g]) * inv_elems;
    } else
#endif
    {
        for (int l = 0; l < L; l++) {
            const float *row = x + l * C;
            for (int g = 0; g < groups; g++) {
                const float *r = row + g * cpg;
                float s = 0.0f;
                for (int c = 0; c < cpg; c++) s += r[c];
                gmean[g] += s;
            }
        }
        for (int g = 0; g < groups; g++) gmean[g] *= inv_elems;
        for (int l = 0; l < L; l++) {
            const float *row = x + l * C;
            for (int g = 0; g < groups; g++) {
                const float *r = row + g * cpg;
                float m = gmean[g], q = 0.0f;
                for (int c = 0; c < cpg; c++) {
                    float d = r[c] - m;
                    q += d * d;
                }
                gvar[g] += q;
            }
        }
        for (int g = 0; g < groups; g++) gvar[g] *= inv_elems;
    }

    float scale[64], bias[64];
    for (int g = 0; g < groups; g++) {
        float mean = gmean[g];
        float inv = 1.0f / vc_sqrtf(gvar[g] + 1e-5f);
        int c0 = g * cpg;
        for (int c = 0; c < cpg; c++) {
            float sc = w[c0 + c] * inv;
            scale[c0 + c] = sc;
            bias[c0 + c] = b[c0 + c] - mean * sc;
        }
    }

    for (int l = 0; l < L; l++) {
        float *row = x + l * C;
#if defined(VC_USE_NEON)
        for (int c = 0; c < C; c += 8) {
            vst1q_f32(row + c,     vfmaq_f32(vld1q_f32(bias + c),     vld1q_f32(row + c),     vld1q_f32(scale + c)));
            vst1q_f32(row + c + 4, vfmaq_f32(vld1q_f32(bias + c + 4), vld1q_f32(row + c + 4), vld1q_f32(scale + c + 4)));
        }
#elif defined(VC_USE_WASM_SIMD)
        for (int c = 0; c < C; c += 4) {
            wasm_v128_store(row + c, wasm_f32x4_add(wasm_v128_load(bias + c), wasm_f32x4_mul(wasm_v128_load(row + c), wasm_v128_load(scale + c))));
        }
#else
        for (int c = 0; c < C; c++) row[c] = row[c] * scale[c] + bias[c];
#endif
    }
    vc_gelu_vec(x, L * C);
}

static inline float vc_dot_f32(const float *a, const float *b, int n) {
#if defined(VC_USE_NEON)
    float32x4_t s0 = vdupq_n_f32(0.0f), s1 = vdupq_n_f32(0.0f);
    for (int i = 0; i < n; i += 8) {
        s0 = vfmaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
        s1 = vfmaq_f32(s1, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
    }
    return vaddvq_f32(vaddq_f32(s0, s1));
#elif defined(VC_USE_WASM_SIMD)
    v128_t s0 = wasm_f32x4_splat(0.0f), s1 = wasm_f32x4_splat(0.0f);
    for (int i = 0; i < n; i += 8) {
        s0 = wasm_f32x4_add(s0, wasm_f32x4_mul(wasm_v128_load(a + i), wasm_v128_load(b + i)));
        s1 = wasm_f32x4_add(s1, wasm_f32x4_mul(wasm_v128_load(a + i + 4), wasm_v128_load(b + i + 4)));
    }
    v128_t s = wasm_f32x4_add(s0, s1);
    return wasm_f32x4_extract_lane(s, 0) + wasm_f32x4_extract_lane(s, 1) +
           wasm_f32x4_extract_lane(s, 2) + wasm_f32x4_extract_lane(s, 3);
#else
    float acc = 0.0f;
    for (int i = 0; i < n; i++) acc += a[i] * b[i];
    return acc;
#endif
}

/* INT8 4-pos x 4-oc SIMD Conv1d(K=3, s=2, p=1) on w_q[C_out/4, k_dim/16, 4, 16] (v4 stem) */
static VC_NOINLINE void vc_conv1d_k3s2_lc_q8(
    const float *in_pad, int C_in,
    const int8_t *w_q, const float *w_sc, const float *b, int C_out,
    float *out_lc, int L_out
) {
    const int k_dim = 3 * C_in; /* 96 or 144 */
    const int n_kb = k_dim >> 4; /* 6 or 9 */
    const int stride = 2 * C_in;
    float xsc[20];

#if defined(VC_USE_WASM_SIMD) || defined(VC_USE_AVX2)
    int16_t xq16[20 * 144];
    for (int o = 0; o < L_out; o++) {
        const float *xp = in_pad + o * stride;
        int16_t *dst = xq16 + o * k_dim;
        float amax = 0.0f;
        for (int k = 0; k < k_dim; k++) {
            float a = vc_fabsf(xp[k]);
            if (a > amax) amax = a;
        }
        float sc = amax * (1.0f / 16383.0f);
        xsc[o] = sc;
        float inv = (sc > 1e-12f) ? (1.0f / sc) : 0.0f;
#if defined(VC_USE_WASM_SIMD)
        v128_t vinv = wasm_f32x4_splat(inv);
        v128_t vmin_q = wasm_f32x4_splat(-16383.0f), vmax_q = wasm_f32x4_splat(16383.0f);
        for (int k = 0; k < k_dim; k += 8) {
            v128_t f0 = wasm_f32x4_max(wasm_f32x4_min(wasm_f32x4_mul(wasm_v128_load(xp + k),     vinv), vmax_q), vmin_q);
            v128_t f1 = wasm_f32x4_max(wasm_f32x4_min(wasm_f32x4_mul(wasm_v128_load(xp + k + 4), vinv), vmax_q), vmin_q);
            wasm_v128_store(dst + k, wasm_i16x8_narrow_i32x4(
                wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(f0)),
                wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(f1))
            ));
        }
#else
        for (int k = 0; k < k_dim; k++) {
            float v = xp[k] * inv;
            int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
            if (iv > 16383) iv = 16383;
            if (iv < -16383) iv = -16383;
            dst[k] = (int16_t)iv;
        }
#endif
    }
    for (int oc = 0; oc < C_out; oc += 4) {
        const int8_t *wp_oc = w_q + (size_t)(oc >> 2) * (size_t)n_kb * 64u;
        for (int o = 0; o < L_out; o++) {
            const int16_t *xp = xq16 + o * k_dim;
#if defined(VC_USE_WASM_SIMD)
            v128_t d0 = wasm_i32x4_splat(0), d1 = wasm_i32x4_splat(0);
            v128_t d2 = wasm_i32x4_splat(0), d3 = wasm_i32x4_splat(0);
            for (int kb = 0; kb < n_kb; kb++) {
                const int8_t *wp = wp_oc + kb * 64;
                v128_t x0 = wasm_v128_load(xp + kb * 16 + 0);
                v128_t x1 = wasm_v128_load(xp + kb * 16 + 8);
                v128_t wb;
                wb = wasm_v128_load(wp + 0);
                d0 = wasm_i32x4_add(d0, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                       wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
                wb = wasm_v128_load(wp + 16);
                d1 = wasm_i32x4_add(d1, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                       wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
                wb = wasm_v128_load(wp + 32);
                d2 = wasm_i32x4_add(d2, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                       wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
                wb = wasm_v128_load(wp + 48);
                d3 = wasm_i32x4_add(d3, wasm_i32x4_add(wasm_i32x4_dot_i16x8(wasm_i16x8_extend_low_i8x16(wb), x0),
                                                       wasm_i32x4_dot_i16x8(wasm_i16x8_extend_high_i8x16(wb), x1)));
            }
            v128_t t0 = wasm_i32x4_add(wasm_i32x4_shuffle(d0, d1, 0, 2, 4, 6), wasm_i32x4_shuffle(d0, d1, 1, 3, 5, 7));
            v128_t t1 = wasm_i32x4_add(wasm_i32x4_shuffle(d2, d3, 0, 2, 4, 6), wasm_i32x4_shuffle(d2, d3, 1, 3, 5, 7));
            v128_t sum4 = wasm_i32x4_add(wasm_i32x4_shuffle(t0, t1, 0, 2, 4, 6), wasm_i32x4_shuffle(t0, t1, 1, 3, 5, 7));
            v128_t res = wasm_f32x4_add(wasm_v128_load(b + oc),
                wasm_f32x4_mul(wasm_f32x4_convert_i32x4(sum4),
                               wasm_f32x4_mul(wasm_v128_load(w_sc + oc), wasm_f32x4_splat(xsc[o]))));
            wasm_v128_store(out_lc + o * C_out + oc, res);
#else
            __m256i d0 = _mm256_setzero_si256(), d1 = _mm256_setzero_si256();
            __m256i d2 = _mm256_setzero_si256(), d3 = _mm256_setzero_si256();
            for (int kb = 0; kb < n_kb; kb++) {
                const int8_t *wp = wp_oc + kb * 64;
                __m256i xv = _mm256_loadu_si256((const __m256i *)(xp + kb * 16));
                d0 = _mm256_add_epi32(d0, _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(wp + 0))),  xv));
                d1 = _mm256_add_epi32(d1, _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(wp + 16))), xv));
                d2 = _mm256_add_epi32(d2, _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(wp + 32))), xv));
                d3 = _mm256_add_epi32(d3, _mm256_madd_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(wp + 48))), xv));
            }
#define VC_CHSUM(V, DST) do { \
    __m128i s = _mm_add_epi32(_mm256_castsi256_si128(V), _mm256_extracti128_si256(V, 1)); \
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E)); \
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1)); \
    (DST) = _mm_cvtsi128_si32(s); \
} while (0)
            int32_t s0, s1, s2, s3;
            VC_CHSUM(d0, s0); VC_CHSUM(d1, s1); VC_CHSUM(d2, s2); VC_CHSUM(d3, s3);
#undef VC_CHSUM
            __m128 res = _mm_add_ps(_mm_loadu_ps(b + oc),
                _mm_mul_ps(_mm_cvtepi32_ps(_mm_set_epi32(s3, s2, s1, s0)),
                           _mm_mul_ps(_mm_loadu_ps(w_sc + oc), _mm_set1_ps(xsc[o]))));
            _mm_storeu_ps(out_lc + o * C_out + oc, res);
#endif
        }
    }
#else
    int8_t xq[20 * 144];
    for (int o = 0; o < L_out; o++) {
        const float *xp = in_pad + o * stride;
        int8_t *dst = xq + o * k_dim;
#if defined(VC_USE_NEON)
        float32x4_t vmax0 = vdupq_n_f32(0.0f), vmax1 = vdupq_n_f32(0.0f);
        for (int k = 0; k < k_dim; k += 8) {
            vmax0 = vmaxq_f32(vmax0, vabsq_f32(vld1q_f32(xp + k)));
            vmax1 = vmaxq_f32(vmax1, vabsq_f32(vld1q_f32(xp + k + 4)));
        }
        float sc = vmaxvq_f32(vmaxq_f32(vmax0, vmax1)) * (1.0f / 127.0f);
        xsc[o] = sc;
        float32x4_t vinv = vdupq_n_f32((sc > 1e-12f) ? (1.0f / sc) : 0.0f);
        for (int k = 0; k < k_dim; k += 16) {
            int32x4_t q0 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(xp + k + 0),  vinv));
            int32x4_t q1 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(xp + k + 4),  vinv));
            int32x4_t q2 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(xp + k + 8),  vinv));
            int32x4_t q3 = vcvtnq_s32_f32(vmulq_f32(vld1q_f32(xp + k + 12), vinv));
            int16x8_t p0 = vcombine_s16(vqmovn_s32(q0), vqmovn_s32(q1));
            int16x8_t p1 = vcombine_s16(vqmovn_s32(q2), vqmovn_s32(q3));
            vst1q_s8(dst + k, vcombine_s8(vqmovn_s16(p0), vqmovn_s16(p1)));
        }
#else
        float amax = 0.0f;
        for (int k = 0; k < k_dim; k++) {
            float a = vc_fabsf(xp[k]);
            if (a > amax) amax = a;
        }
        float sc = amax * (1.0f / 127.0f);
        xsc[o] = sc;
        float inv = (sc > 1e-12f) ? (1.0f / sc) : 0.0f;
        for (int k = 0; k < k_dim; k++) {
            float v = xp[k] * inv;
            int32_t iv = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
            if (iv > 127) iv = 127;
            if (iv < -127) iv = -127;
            dst[k] = (int8_t)iv;
        }
#endif
    }

    for (int oc = 0; oc < C_out; oc += 4) {
        const int8_t *wp_oc = w_q + (size_t)(oc >> 2) * (size_t)n_kb * 64u;
#if defined(VC_USE_DOTPROD)
        const float32x4_t vb = vld1q_f32(b + oc);
        const float32x4_t vwsc = vld1q_f32(w_sc + oc);
        int o = 0;
        for (; o + 3 < L_out; o += 4) {
            const int8_t *x0 = xq + (o + 0) * k_dim;
            const int8_t *x1 = xq + (o + 1) * k_dim;
            const int8_t *x2 = xq + (o + 2) * k_dim;
            const int8_t *x3 = xq + (o + 3) * k_dim;
            int32x4_t a00 = vdupq_n_s32(0), a01 = vdupq_n_s32(0), a02 = vdupq_n_s32(0), a03 = vdupq_n_s32(0);
            int32x4_t a10 = vdupq_n_s32(0), a11 = vdupq_n_s32(0), a12 = vdupq_n_s32(0), a13 = vdupq_n_s32(0);
            int32x4_t a20 = vdupq_n_s32(0), a21 = vdupq_n_s32(0), a22 = vdupq_n_s32(0), a23 = vdupq_n_s32(0);
            int32x4_t a30 = vdupq_n_s32(0), a31 = vdupq_n_s32(0), a32 = vdupq_n_s32(0), a33 = vdupq_n_s32(0);
            for (int kb = 0; kb < n_kb; kb++) {
                const int8_t *wp = wp_oc + kb * 64;
                int8x16_t w0 = vld1q_s8(wp + 0),  w1 = vld1q_s8(wp + 16);
                int8x16_t w2 = vld1q_s8(wp + 32), w3 = vld1q_s8(wp + 48);
                int8x16_t xv0 = vld1q_s8(x0 + kb * 16), xv1 = vld1q_s8(x1 + kb * 16);
                int8x16_t xv2 = vld1q_s8(x2 + kb * 16), xv3 = vld1q_s8(x3 + kb * 16);
                a00 = vdotq_s32(a00, w0, xv0); a01 = vdotq_s32(a01, w1, xv0); a02 = vdotq_s32(a02, w2, xv0); a03 = vdotq_s32(a03, w3, xv0);
                a10 = vdotq_s32(a10, w0, xv1); a11 = vdotq_s32(a11, w1, xv1); a12 = vdotq_s32(a12, w2, xv1); a13 = vdotq_s32(a13, w3, xv1);
                a20 = vdotq_s32(a20, w0, xv2); a21 = vdotq_s32(a21, w1, xv2); a22 = vdotq_s32(a22, w2, xv2); a23 = vdotq_s32(a23, w3, xv2);
                a30 = vdotq_s32(a30, w0, xv3); a31 = vdotq_s32(a31, w1, xv3); a32 = vdotq_s32(a32, w2, xv3); a33 = vdotq_s32(a33, w3, xv3);
            }
            int32x4_t s0 = vpaddq_s32(vpaddq_s32(a00, a01), vpaddq_s32(a02, a03));
            int32x4_t s1 = vpaddq_s32(vpaddq_s32(a10, a11), vpaddq_s32(a12, a13));
            int32x4_t s2 = vpaddq_s32(vpaddq_s32(a20, a21), vpaddq_s32(a22, a23));
            int32x4_t s3 = vpaddq_s32(vpaddq_s32(a30, a31), vpaddq_s32(a32, a33));
            vst1q_f32(out_lc + (o + 0) * C_out + oc, vfmaq_f32(vb, vcvtq_f32_s32(s0), vmulq_n_f32(vwsc, xsc[o + 0])));
            vst1q_f32(out_lc + (o + 1) * C_out + oc, vfmaq_f32(vb, vcvtq_f32_s32(s1), vmulq_n_f32(vwsc, xsc[o + 1])));
            vst1q_f32(out_lc + (o + 2) * C_out + oc, vfmaq_f32(vb, vcvtq_f32_s32(s2), vmulq_n_f32(vwsc, xsc[o + 2])));
            vst1q_f32(out_lc + (o + 3) * C_out + oc, vfmaq_f32(vb, vcvtq_f32_s32(s3), vmulq_n_f32(vwsc, xsc[o + 3])));
        }
        for (; o < L_out; o++) {
            const int8_t *x0 = xq + o * k_dim;
            int32x4_t a0 = vdupq_n_s32(0), a1 = vdupq_n_s32(0), a2 = vdupq_n_s32(0), a3 = vdupq_n_s32(0);
            for (int kb = 0; kb < n_kb; kb++) {
                const int8_t *wp = wp_oc + kb * 64;
                int8x16_t xv = vld1q_s8(x0 + kb * 16);
                a0 = vdotq_s32(a0, vld1q_s8(wp + 0),  xv);
                a1 = vdotq_s32(a1, vld1q_s8(wp + 16), xv);
                a2 = vdotq_s32(a2, vld1q_s8(wp + 32), xv);
                a3 = vdotq_s32(a3, vld1q_s8(wp + 48), xv);
            }
            int32x4_t s0 = vpaddq_s32(vpaddq_s32(a0, a1), vpaddq_s32(a2, a3));
            vst1q_f32(out_lc + o * C_out + oc, vfmaq_f32(vb, vcvtq_f32_s32(s0), vmulq_n_f32(vwsc, xsc[o])));
        }
#else
        for (int o = 0; o < L_out; o++) {
            const int8_t *xp = xq + o * k_dim;
            int32_t d[4] = {0, 0, 0, 0};
            for (int kb = 0; kb < n_kb; kb++) {
                const int8_t *wp = wp_oc + kb * 64;
                const int8_t *xk = xp + kb * 16;
                for (int r = 0; r < 4; r++) {
                    const int8_t *wr = wp + r * 16;
                    int32_t acc = d[r];
                    for (int j = 0; j < 16; j++) acc += (int32_t)wr[j] * (int32_t)xk[j];
                    d[r] = acc;
                }
            }
            for (int r = 0; r < 4; r++) {
                out_lc[o * C_out + oc + r] = b[oc + r] + (float)d[r] * (w_sc[oc + r] * xsc[o]);
            }
        }
#endif
    }
#endif
}

/* BLIS-style 4-pos x 4-oc FP32 SIMD Conv1d(K=3, s=2, p=1) on w_packed[C_out/4, 3*C_in, 4] (v3 stem) */
static VC_NOINLINE void vc_conv1d_k3s2_lc(
    const float *in_pad, int C_in,
    const float *w_pack, const float *b, int C_out,
    float *out_lc, int L_out
) {
    const int k_dim = 3 * C_in;
    const int stride = 2 * C_in;
    for (int oc = 0; oc < C_out; oc += 4) {
        const float *wp = w_pack + (size_t)(oc >> 2) * (size_t)k_dim * 4u;
        int o = 0;
        for (; o + 3 < L_out; o += 4) {
            const float *x0 = in_pad + (o + 0) * stride;
            const float *x1 = in_pad + (o + 1) * stride;
            const float *x2 = in_pad + (o + 2) * stride;
            const float *x3 = in_pad + (o + 3) * stride;
#if defined(VC_USE_NEON)
            float32x4_t c0a = vld1q_f32(b + oc), c0b = vdupq_n_f32(0.0f);
            float32x4_t c1a = c0a, c1b = vdupq_n_f32(0.0f);
            float32x4_t c2a = c0a, c2b = vdupq_n_f32(0.0f);
            float32x4_t c3a = c0a, c3b = vdupq_n_f32(0.0f);
            for (int k = 0; k < k_dim; k += 4) {
                float32x4_t w0 = vld1q_f32(wp + (k + 0) * 4);
                float32x4_t w1 = vld1q_f32(wp + (k + 1) * 4);
                float32x4_t w2 = vld1q_f32(wp + (k + 2) * 4);
                float32x4_t w3 = vld1q_f32(wp + (k + 3) * 4);
                float32x4_t xv0 = vld1q_f32(x0 + k), xv1 = vld1q_f32(x1 + k);
                float32x4_t xv2 = vld1q_f32(x2 + k), xv3 = vld1q_f32(x3 + k);
                c0a = vfmaq_laneq_f32(c0a, w0, xv0, 0); c0b = vfmaq_laneq_f32(c0b, w1, xv0, 1);
                c1a = vfmaq_laneq_f32(c1a, w0, xv1, 0); c1b = vfmaq_laneq_f32(c1b, w1, xv1, 1);
                c2a = vfmaq_laneq_f32(c2a, w0, xv2, 0); c2b = vfmaq_laneq_f32(c2b, w1, xv2, 1);
                c3a = vfmaq_laneq_f32(c3a, w0, xv3, 0); c3b = vfmaq_laneq_f32(c3b, w1, xv3, 1);
                c0a = vfmaq_laneq_f32(c0a, w2, xv0, 2); c0b = vfmaq_laneq_f32(c0b, w3, xv0, 3);
                c1a = vfmaq_laneq_f32(c1a, w2, xv1, 2); c1b = vfmaq_laneq_f32(c1b, w3, xv1, 3);
                c2a = vfmaq_laneq_f32(c2a, w2, xv2, 2); c2b = vfmaq_laneq_f32(c2b, w3, xv2, 3);
                c3a = vfmaq_laneq_f32(c3a, w2, xv3, 2); c3b = vfmaq_laneq_f32(c3b, w3, xv3, 3);
            }
            vst1q_f32(out_lc + (o + 0) * C_out + oc, vaddq_f32(c0a, c0b));
            vst1q_f32(out_lc + (o + 1) * C_out + oc, vaddq_f32(c1a, c1b));
            vst1q_f32(out_lc + (o + 2) * C_out + oc, vaddq_f32(c2a, c2b));
            vst1q_f32(out_lc + (o + 3) * C_out + oc, vaddq_f32(c3a, c3b));
#elif defined(VC_USE_WASM_SIMD)
            v128_t c0a = wasm_v128_load(b + oc), c0b = wasm_f32x4_splat(0.0f);
            v128_t c1a = c0a, c1b = wasm_f32x4_splat(0.0f);
            v128_t c2a = c0a, c2b = wasm_f32x4_splat(0.0f);
            v128_t c3a = c0a, c3b = wasm_f32x4_splat(0.0f);
            for (int k = 0; k < k_dim; k += 4) {
                v128_t w0 = wasm_v128_load(wp + (k + 0) * 4);
                v128_t w1 = wasm_v128_load(wp + (k + 1) * 4);
                v128_t w2 = wasm_v128_load(wp + (k + 2) * 4);
                v128_t w3 = wasm_v128_load(wp + (k + 3) * 4);
                v128_t xv0 = wasm_v128_load(x0 + k), xv1 = wasm_v128_load(x1 + k);
                v128_t xv2 = wasm_v128_load(x2 + k), xv3 = wasm_v128_load(x3 + k);
                c0a = wasm_f32x4_add(c0a, wasm_f32x4_mul(w0, wasm_i32x4_shuffle(xv0, xv0, 0,0,0,0)));
                c0b = wasm_f32x4_add(c0b, wasm_f32x4_mul(w1, wasm_i32x4_shuffle(xv0, xv0, 1,1,1,1)));
                c1a = wasm_f32x4_add(c1a, wasm_f32x4_mul(w0, wasm_i32x4_shuffle(xv1, xv1, 0,0,0,0)));
                c1b = wasm_f32x4_add(c1b, wasm_f32x4_mul(w1, wasm_i32x4_shuffle(xv1, xv1, 1,1,1,1)));
                c2a = wasm_f32x4_add(c2a, wasm_f32x4_mul(w0, wasm_i32x4_shuffle(xv2, xv2, 0,0,0,0)));
                c2b = wasm_f32x4_add(c2b, wasm_f32x4_mul(w1, wasm_i32x4_shuffle(xv2, xv2, 1,1,1,1)));
                c3a = wasm_f32x4_add(c3a, wasm_f32x4_mul(w0, wasm_i32x4_shuffle(xv3, xv3, 0,0,0,0)));
                c3b = wasm_f32x4_add(c3b, wasm_f32x4_mul(w1, wasm_i32x4_shuffle(xv3, xv3, 1,1,1,1)));
                c0a = wasm_f32x4_add(c0a, wasm_f32x4_mul(w2, wasm_i32x4_shuffle(xv0, xv0, 2,2,2,2)));
                c0b = wasm_f32x4_add(c0b, wasm_f32x4_mul(w3, wasm_i32x4_shuffle(xv0, xv0, 3,3,3,3)));
                c1a = wasm_f32x4_add(c1a, wasm_f32x4_mul(w2, wasm_i32x4_shuffle(xv1, xv1, 2,2,2,2)));
                c1b = wasm_f32x4_add(c1b, wasm_f32x4_mul(w3, wasm_i32x4_shuffle(xv1, xv1, 3,3,3,3)));
                c2a = wasm_f32x4_add(c2a, wasm_f32x4_mul(w2, wasm_i32x4_shuffle(xv2, xv2, 2,2,2,2)));
                c2b = wasm_f32x4_add(c2b, wasm_f32x4_mul(w3, wasm_i32x4_shuffle(xv2, xv2, 3,3,3,3)));
                c3a = wasm_f32x4_add(c3a, wasm_f32x4_mul(w2, wasm_i32x4_shuffle(xv3, xv3, 2,2,2,2)));
                c3b = wasm_f32x4_add(c3b, wasm_f32x4_mul(w3, wasm_i32x4_shuffle(xv3, xv3, 3,3,3,3)));
            }
            wasm_v128_store(out_lc + (o + 0) * C_out + oc, wasm_f32x4_add(c0a, c0b));
            wasm_v128_store(out_lc + (o + 1) * C_out + oc, wasm_f32x4_add(c1a, c1b));
            wasm_v128_store(out_lc + (o + 2) * C_out + oc, wasm_f32x4_add(c2a, c2b));
            wasm_v128_store(out_lc + (o + 3) * C_out + oc, wasm_f32x4_add(c3a, c3b));
#else
            float c0[4], c1[4], c2[4], c3[4];
            for (int i = 0; i < 4; i++) c0[i] = c1[i] = c2[i] = c3[i] = b[oc + i];
            for (int k = 0; k < k_dim; k++) {
                const float *wk = wp + k * 4;
                for (int i = 0; i < 4; i++) {
                    c0[i] += wk[i] * x0[k]; c1[i] += wk[i] * x1[k];
                    c2[i] += wk[i] * x2[k]; c3[i] += wk[i] * x3[k];
                }
            }
            for (int i = 0; i < 4; i++) {
                out_lc[(o + 0) * C_out + oc + i] = c0[i];
                out_lc[(o + 1) * C_out + oc + i] = c1[i];
                out_lc[(o + 2) * C_out + oc + i] = c2[i];
                out_lc[(o + 3) * C_out + oc + i] = c3[i];
            }
#endif
        }
        for (; o < L_out; o++) {
            const float *x0 = in_pad + o * stride;
#if defined(VC_USE_NEON)
            float32x4_t c0 = vld1q_f32(b + oc);
            for (int k = 0; k < k_dim; k += 4) {
                float32x4_t xv = vld1q_f32(x0 + k);
                c0 = vfmaq_laneq_f32(c0, vld1q_f32(wp + (k + 0) * 4), xv, 0);
                c0 = vfmaq_laneq_f32(c0, vld1q_f32(wp + (k + 1) * 4), xv, 1);
                c0 = vfmaq_laneq_f32(c0, vld1q_f32(wp + (k + 2) * 4), xv, 2);
                c0 = vfmaq_laneq_f32(c0, vld1q_f32(wp + (k + 3) * 4), xv, 3);
            }
            vst1q_f32(out_lc + o * C_out + oc, c0);
#elif defined(VC_USE_WASM_SIMD)
            v128_t c0 = wasm_v128_load(b + oc);
            for (int k = 0; k < k_dim; k++) {
                c0 = wasm_f32x4_add(c0, wasm_f32x4_mul(wasm_v128_load(wp + k * 4), wasm_f32x4_splat(x0[k])));
            }
            wasm_v128_store(out_lc + o * C_out + oc, c0);
#else
            float c0[4];
            for (int i = 0; i < 4; i++) c0[i] = b[oc + i];
            for (int k = 0; k < k_dim; k++) {
                const float *wk = wp + k * 4;
                for (int i = 0; i < 4; i++) c0[i] += wk[i] * x0[k];
            }
            for (int i = 0; i < 4; i++) out_lc[o * C_out + oc + i] = c0[i];
#endif
        }
    }
}

/* --- Dual-Real-in-One 512-pt Radix-2 FFT + Sparse 80-bin Log-Mel Frontend --- */

static VC_NOINLINE void vc_rfft_dual_power512(
    const vc_weights_t *w, const float *f0, const float *f1, float *p0, float *p1
) {
    float re[512];
    float im[512];
    vc_zero(re, sizeof(re));
    vc_zero(im, sizeof(im));
    const float *hann = w->hann;
    const uint16_t *bitrev = w->fft_bitrev;
    for (int i = 0; i < 400; i++) {
        uint16_t br = bitrev[i];
        float hw = hann[i];
        re[br] = f0[i] * hw;
        im[br] = f1[i] * hw;
    }
    /* Stage 1 (len=2) + Stage 2 (len=4) unrolled */
    for (int i = 0; i < 512; i += 4) {
        float r0 = re[i+0], i0 = im[i+0], r1 = re[i+1], i1 = im[i+1];
        float r2 = re[i+2], i2 = im[i+2], r3 = re[i+3], i3 = im[i+3];
        float ar0 = r0 + r1, ai0 = i0 + i1, ar1 = r0 - r1, ai1 = i0 - i1;
        float ar2 = r2 + r3, ai2 = i2 + i3, ar3 = r2 - r3, ai3 = i2 - i3;
        re[i+0] = ar0 + ar2; im[i+0] = ai0 + ai2;
        re[i+2] = ar0 - ar2; im[i+2] = ai0 - ai2;
        re[i+1] = ar1 + ai3; im[i+1] = ai1 - ar3;
        re[i+3] = ar1 - ai3; im[i+3] = ai1 + ar3;
    }
    const float *fcos = w->fft_cos;
    const float *fsin = w->fft_sin;
    for (int len = 8; len <= 256; len <<= 1) {
        int half = len >> 1;
        int step = 512 / len;
        for (int i = 0; i < 512; i += len) {
#if defined(VC_USE_NEON)
            for (int j = 0; j < half; j += 4) {
                float twr_a[4], twi_a[4];
                twr_a[0] = fcos[(j + 0) * step]; twi_a[0] = fsin[(j + 0) * step];
                twr_a[1] = fcos[(j + 1) * step]; twi_a[1] = fsin[(j + 1) * step];
                twr_a[2] = fcos[(j + 2) * step]; twi_a[2] = fsin[(j + 2) * step];
                twr_a[3] = fcos[(j + 3) * step]; twi_a[3] = fsin[(j + 3) * step];
                float32x4_t wr = vld1q_f32(twr_a), wi = vld1q_f32(twi_a);
                float32x4_t ur = vld1q_f32(re + i + j),        ui = vld1q_f32(im + i + j);
                float32x4_t xr = vld1q_f32(re + i + j + half), xi = vld1q_f32(im + i + j + half);
                float32x4_t vr = vfmsq_f32(vmulq_f32(xr, wr), xi, wi);
                float32x4_t vi = vfmaq_f32(vmulq_f32(xr, wi), xi, wr);
                vst1q_f32(re + i + j,        vaddq_f32(ur, vr));
                vst1q_f32(im + i + j,        vaddq_f32(ui, vi));
                vst1q_f32(re + i + j + half, vsubq_f32(ur, vr));
                vst1q_f32(im + i + j + half, vsubq_f32(ui, vi));
            }
#else
            for (int j = 0; j < half; j++) {
                int tw = j * step;
                float wr = fcos[tw], wi = fsin[tw];
                float u_re = re[i + j], u_im = im[i + j];
                float xr = re[i + j + half], xi = im[i + j + half];
                float v_re = xr * wr - xi * wi;
                float v_im = xr * wi + xi * wr;
                re[i + j] = u_re + v_re; im[i + j] = u_im + v_im;
                re[i + j + half] = u_re - v_re; im[i + j + half] = u_im - v_im;
            }
#endif
        }
    }
    /* Final stage (len=512, step=1): 4-wide SIMD contiguous twiddles */
#if defined(VC_USE_NEON)
    for (int j = 0; j < 256; j += 4) {
        float32x4_t wr = vld1q_f32(fcos + j), wi = vld1q_f32(fsin + j);
        float32x4_t ur = vld1q_f32(re + j),   ui = vld1q_f32(im + j);
        float32x4_t xr = vld1q_f32(re + j + 256), xi = vld1q_f32(im + j + 256);
        float32x4_t vr = vfmsq_f32(vmulq_f32(xr, wr), xi, wi);
        float32x4_t vi = vfmaq_f32(vmulq_f32(xr, wi), xi, wr);
        vst1q_f32(re + j,       vaddq_f32(ur, vr));
        vst1q_f32(im + j,       vaddq_f32(ui, vi));
        vst1q_f32(re + j + 256, vsubq_f32(ur, vr));
        vst1q_f32(im + j + 256, vsubq_f32(ui, vi));
    }
#elif defined(VC_USE_WASM_SIMD)
    for (int j = 0; j < 256; j += 4) {
        v128_t wr = wasm_v128_load(fcos + j), wi = wasm_v128_load(fsin + j);
        v128_t ur = wasm_v128_load(re + j),   ui = wasm_v128_load(im + j);
        v128_t xr = wasm_v128_load(re + j + 256), xi = wasm_v128_load(im + j + 256);
        v128_t vr = wasm_f32x4_sub(wasm_f32x4_mul(xr, wr), wasm_f32x4_mul(xi, wi));
        v128_t vi = wasm_f32x4_add(wasm_f32x4_mul(xr, wi), wasm_f32x4_mul(xi, wr));
        wasm_v128_store(re + j,       wasm_f32x4_add(ur, vr));
        wasm_v128_store(im + j,       wasm_f32x4_add(ui, vi));
        wasm_v128_store(re + j + 256, wasm_f32x4_sub(ur, vr));
        wasm_v128_store(im + j + 256, wasm_f32x4_sub(ui, vi));
    }
#else
    for (int j = 0; j < 256; j++) {
        float wr = fcos[j], wi = fsin[j];
        float u_re = re[j], u_im = im[j];
        float xr = re[j + 256], xi = im[j + 256];
        float v_re = xr * wr - xi * wi;
        float v_im = xr * wi + xi * wr;
        re[j] = u_re + v_re; im[j] = u_im + v_im;
        re[j + 256] = u_re - v_re; im[j + 256] = u_im - v_im;
    }
#endif
    /* Conjugate-symmetry split: two real power spectra from one complex FFT */
    p0[0] = re[0] * re[0];
    p1[0] = im[0] * im[0];
    p0[256] = re[256] * re[256];
    p1[256] = im[256] * im[256];
    for (int k = 1; k < 256; k++) {
        int nk = 512 - k;
        float r0 = 0.5f * (re[k] + re[nk]);
        float i0 = 0.5f * (im[k] - im[nk]);
        float r1 = 0.5f * (im[k] + im[nk]);
        float i1 = 0.5f * (re[nk] - re[k]);
        p0[k] = r0 * r0 + i0 * i0;
        p1[k] = r1 * r1 + i1 * i1;
    }
}

VC_API void vc_stream_extract_mel(vc_stream_t *s, const float *pcm320, float *mel_out160) {
    if (!s || !s->w || !pcm320 || !mel_out160) return;
    const vc_weights_t *w = s->w;
    float combined[560];
    for (int i = 0; i < 240; i++) combined[i] = s->pcm_buf[i];
    for (int i = 0; i < 320; i++) {
        float v = pcm320[i];
        combined[240 + i] = ((v == v) && v > -1e30f && v < 1e30f) ? v : 0.0f;
    }
    for (int i = 0; i < 240; i++) s->pcm_buf[i] = combined[320 + i];

    float p0[257], p1[257];
    vc_rfft_dual_power512(w, combined, combined + 160, p0, p1);
    const float *mp = w->mel_packed;
    float raw0[80], raw1[80];
    for (int m = 0; m < 80; m++) {
        uint16_t ks = w->mel_start[m];
        uint16_t ke = w->mel_end[m];
        float a0 = 0.0f, a1 = 0.0f;
        for (uint16_t k = ks; k < ke; k++) {
            float fw = *mp++;
            a0 += p0[k] * fw;
            a1 += p1[k] * fw;
        }
        raw0[m] = a0 > 0.0f ? (a0 + 1e-6f) : 1e-6f;
        raw1[m] = a1 > 0.0f ? (a1 + 1e-6f) : 1e-6f;
    }
#if defined(VC_USE_NEON)
    const float32x4_t c6 = vdupq_n_f32(6.0f), c025 = vdupq_n_f32(0.25f);
    for (int m = 0; m < 80; m += 4) {
        vst1q_f32(mel_out160 + m,      vmulq_f32(vaddq_f32(vc_log_f32x4(vld1q_f32(raw0 + m)), c6), c025));
        vst1q_f32(mel_out160 + 80 + m, vmulq_f32(vaddq_f32(vc_log_f32x4(vld1q_f32(raw1 + m)), c6), c025));
    }
#else
    for (int m = 0; m < 80; m++) {
        mel_out160[m]      = (vc_logf(raw0[m]) + 6.0f) * 0.25f;
        mel_out160[80 + m] = (vc_logf(raw1[m]) + 6.0f) * 0.25f;
    }
#endif
}

/* --- Core 50 Hz Streaming Neural Step --- */

VC_API void vc_stream_step_mel(
    vc_stream_t *s, const float *mel160, float *cue_probs10, float *speech_prob_out
) {
    if (!s || !s->w || !mel160) return;
    const vc_weights_t *w = s->w;

    /* 1. SpectralFreqStem in zero-branch [L, C] layout */
    float mel_pad[2][84];
    mel_pad[0][0] = mel_pad[0][1] = mel_pad[0][82] = mel_pad[0][83] = 0.0f;
    mel_pad[1][0] = mel_pad[1][1] = mel_pad[1][82] = mel_pad[1][83] = 0.0f;
    for (int i = 0; i < 80; i++) {
        float v0 = mel160[i], v1 = mel160[80 + i];
        mel_pad[0][2 + i] = ((v0 == v0) && v0 > -1e30f && v0 < 1e30f) ? v0 : 0.0f;
        mel_pad[1][2 + i] = ((v1 == v1) && v1 > -1e30f && v1 < 1e30f) ? v1 : 0.0f;
    }

    float s1_pad[42 * 32];
    vc_zero(s1_pad, 32 * sizeof(float));
    vc_zero(s1_pad + 41 * 32, 32 * sizeof(float));
    for (int o = 0; o < 40; o++) {
        const float *m0 = mel_pad[0] + o * 2;
        const float *m1 = mel_pad[1] + o * 2;
        float *y = s1_pad + (o + 1) * 32;
#if defined(VC_USE_NEON)
        float32x4_t a0 = vld1q_f32(m0), a1 = vld1q_f32(m1);
        float m04 = m0[4], m14 = m1[4];
        for (int oc = 0; oc < 32; oc++) {
            const float *wc = w->conv1_w + oc * 10;
            float32x4_t p = vfmaq_f32(vmulq_f32(vld1q_f32(wc), a0), vld1q_f32(wc + 5), a1);
            y[oc] = w->conv1_b[oc] + vaddvq_f32(p) + wc[4] * m04 + wc[9] * m14;
        }
#else
        for (int oc = 0; oc < 32; oc++) {
            const float *wc = w->conv1_w + oc * 10;
            y[oc] = w->conv1_b[oc]
                + wc[0] * m0[0] + wc[1] * m0[1] + wc[2] * m0[2] + wc[3] * m0[3] + wc[4] * m0[4]
                + wc[5] * m1[0] + wc[6] * m1[1] + wc[7] * m1[2] + wc[8] * m1[3] + wc[9] * m1[4];
        }
#endif
    }
    vc_groupnorm_gelu_lc(s1_pad + 32, w->gn1_w, w->gn1_b, 40, 32, 8);

    float s2_pad[22 * 48];
    vc_zero(s2_pad, 48 * sizeof(float));
    vc_zero(s2_pad + 21 * 48, 48 * sizeof(float));
    if (w->conv2_q) {
        vc_conv1d_k3s2_lc_q8(s1_pad, 32, w->conv2_q, w->conv2_sc, w->conv2_b, 48, s2_pad + 48, 20);
    } else {
        vc_conv1d_k3s2_lc(s1_pad, 32, w->conv2_w, w->conv2_b, 48, s2_pad + 48, 20);
    }
    vc_groupnorm_gelu_lc(s2_pad + 48, w->gn2_w, w->gn2_b, 20, 48, 8);

    float s3[10 * 64];
    if (w->conv3_q) {
        vc_conv1d_k3s2_lc_q8(s2_pad, 48, w->conv3_q, w->conv3_sc, w->conv3_b, 64, s3, 10);
    } else {
        vc_conv1d_k3s2_lc(s2_pad, 48, w->conv3_w, w->conv3_b, 64, s3, 10);
    }
    vc_groupnorm_gelu_lc(s3, w->gn3_w, w->gn3_b, 10, 64, 8);

    float x[VC_CHANNELS];
    vc_gemv(&w->proj_w, s3, w->proj_b, x);
    vc_layernorm(x, w->stem_ln_w, w->stem_ln_b, VC_CHANNELS, 1e-6f);
    vc_gelu_vec(x, VC_CHANNELS);

    /* 2. 5 x CausalConvNeXtBlock with O(1) packed circular ring caches */
    float dw_out[VC_CHANNELS];
    float mid[VC_HIDDEN];
    float pw2_out[VC_CHANNELS];
    const uint32_t fb = s->ring_frame_bytes;
    const int rmode = (int)s->ring_mode;

    for (int bi = 0; bi < VC_N_BLOCKS; bi++) {
        const int d = VC_DILATIONS[bi];
        const int rlen = VC_RING_LENS[bi];
        const int mask = rlen - 1;
        const int pos = (int)s->ring_pos[bi];
        const int hid = w->block_hidden[bi];
        uint8_t *ring = s->ring_data + (size_t)VC_RING_OFFSETS[bi] * fb;
        const float *dw = w->dw_w[bi];
        const float *db = w->dw_b[bi];

        const float *dw4 = dw + 4 * VC_CHANNELS;
#if defined(VC_USE_NEON)
        for (int c = 0; c < VC_CHANNELS; c += 8) {
            vst1q_f32(dw_out + c,     vfmaq_f32(vld1q_f32(db + c),     vld1q_f32(x + c),     vld1q_f32(dw4 + c)));
            vst1q_f32(dw_out + c + 4, vfmaq_f32(vld1q_f32(db + c + 4), vld1q_f32(x + c + 4), vld1q_f32(dw4 + c + 4)));
        }
#else
        for (int c = 0; c < VC_CHANNELS; c++) {
            dw_out[c] = db[c] + x[c] * dw4[c];
        }
#endif
        for (int k = 0; k < 4; k++) {
            int slot = (pos + k * d) & mask;
            const uint8_t *src = ring + (size_t)slot * fb;
            if (rmode == VC_RING_Q4) {
                vc_ring_acc_q4(dw_out, src, dw + k * VC_CHANNELS);
            } else if (rmode == VC_RING_FP16) {
                vc_ring_acc_f16(dw_out, src, dw + k * VC_CHANNELS);
            } else {
                vc_ring_acc_q8(dw_out, src, dw + k * VC_CHANNELS);
            }
        }
        if (rmode == VC_RING_Q4) {
            vc_ring_pack_q4(ring + (size_t)pos * fb, x);
        } else if (rmode == VC_RING_FP16) {
            vc_ring_pack_f16(ring + (size_t)pos * fb, x);
        } else {
            vc_ring_pack_q8(ring + (size_t)pos * fb, x);
        }
        s->ring_pos[bi] = (uint16_t)((pos + 1) & mask);

        vc_layernorm(dw_out, w->blk_ln_w[bi], w->blk_ln_b[bi], VC_CHANNELS, 1e-6f);
        vc_gemv(&w->pw1_w[bi], dw_out, w->pw1_b[bi], mid);
        vc_gelu_vec(mid, hid);
        vc_gemv(&w->pw2_w[bi], mid, w->pw2_b[bi], pw2_out);
#if defined(VC_USE_NEON)
        for (int c = 0; c < VC_CHANNELS; c += 8) {
            vst1q_f32(x + c,     vaddq_f32(vld1q_f32(x + c),     vld1q_f32(pw2_out + c)));
            vst1q_f32(x + c + 4, vaddq_f32(vld1q_f32(x + c + 4), vld1q_f32(pw2_out + c + 4)));
        }
#else
        for (int c = 0; c < VC_CHANNELS; c++) x[c] += pw2_out[c];
#endif
    }

    /* 3. 2-layer UniGRU(224), linear_before_reset=1 (SIMD gate update) */
    float gi[3 * VC_GRU_HIDDEN];
    float gh[3 * VC_GRU_HIDDEN];
    for (int li = 0; li < VC_GRU_LAYERS; li++) {
        const float *in_vec = (li == 0) ? x : s->gru_h[0];
        float *h = s->gru_h[li];
        vc_gemv(&w->gru_ih[li], in_vec, w->gru_bih[li], gi);
        vc_gemv(&w->gru_hh[li], h, w->gru_bhh[li], gh);
#if defined(VC_USE_NEON)
        const float32x4_t c_one = vdupq_n_f32(1.0f);
        const float32x4_t c_m2 = vdupq_n_f32(-2.0f);
        const uint32x4_t c_sign = vdupq_n_u32(0x80000000u);
        for (int j = 0; j < VC_GRU_HIDDEN; j += 4) {
            float32x4_t r_in = vaddq_f32(vld1q_f32(gi + j), vld1q_f32(gh + j));
            float32x4_t z_in = vaddq_f32(vld1q_f32(gi + VC_GRU_HIDDEN + j), vld1q_f32(gh + VC_GRU_HIDDEN + j));
            float32x4_t r_g = vc_rcp_f32x4(vaddq_f32(c_one, vc_exp4_f32x4(vnegq_f32(r_in))));
            float32x4_t z_g = vc_rcp_f32x4(vaddq_f32(c_one, vc_exp4_f32x4(vnegq_f32(z_in))));
            float32x4_t n_in = vfmaq_f32(vld1q_f32(gi + 2 * VC_GRU_HIDDEN + j), r_g, vld1q_f32(gh + 2 * VC_GRU_HIDDEN + j));
            float32x4_t e2 = vc_exp4_f32x4(vmulq_f32(c_m2, vabsq_f32(n_in)));
            float32x4_t n_abs = vmulq_f32(vsubq_f32(c_one, e2), vc_rcp_f32x4(vaddq_f32(c_one, e2)));
            float32x4_t n_g = vreinterpretq_f32_u32(vorrq_u32(vreinterpretq_u32_f32(n_abs), vandq_u32(vreinterpretq_u32_f32(n_in), c_sign)));
            float32x4_t h_old = vld1q_f32(h + j);
            vst1q_f32(h + j, vfmaq_f32(vmulq_f32(vsubq_f32(c_one, z_g), n_g), z_g, h_old));
        }
#elif defined(VC_USE_WASM_SIMD)
        const v128_t c_one = wasm_f32x4_splat(1.0f);
        const v128_t c_m2 = wasm_f32x4_splat(-2.0f);
        const v128_t c_sign = wasm_i32x4_splat((int32_t)0x80000000u);
        for (int j = 0; j < VC_GRU_HIDDEN; j += 4) {
            v128_t r_in = wasm_f32x4_add(wasm_v128_load(gi + j), wasm_v128_load(gh + j));
            v128_t z_in = wasm_f32x4_add(wasm_v128_load(gi + VC_GRU_HIDDEN + j), wasm_v128_load(gh + VC_GRU_HIDDEN + j));
            v128_t r_g = wasm_f32x4_div(c_one, wasm_f32x4_add(c_one, vc_exp_f32x4(wasm_f32x4_neg(r_in))));
            v128_t z_g = wasm_f32x4_div(c_one, wasm_f32x4_add(c_one, vc_exp_f32x4(wasm_f32x4_neg(z_in))));
            v128_t n_in = wasm_f32x4_add(wasm_v128_load(gi + 2 * VC_GRU_HIDDEN + j), wasm_f32x4_mul(r_g, wasm_v128_load(gh + 2 * VC_GRU_HIDDEN + j)));
            v128_t e2 = vc_exp_f32x4(wasm_f32x4_mul(c_m2, wasm_f32x4_abs(n_in)));
            v128_t n_abs = wasm_f32x4_div(wasm_f32x4_sub(c_one, e2), wasm_f32x4_add(c_one, e2));
            v128_t n_g = wasm_v128_or(n_abs, wasm_v128_and(n_in, c_sign));
            v128_t h_old = wasm_v128_load(h + j);
            wasm_v128_store(h + j, wasm_f32x4_add(wasm_f32x4_mul(wasm_f32x4_sub(c_one, z_g), n_g), wasm_f32x4_mul(z_g, h_old)));
        }
#else
        for (int j = 0; j < VC_GRU_HIDDEN; j++) {
            float r_g = vc_sigmoidf(gi[j] + gh[j]);
            float z_g = vc_sigmoidf(gi[VC_GRU_HIDDEN + j] + gh[VC_GRU_HIDDEN + j]);
            float n_g = vc_tanhf(gi[2 * VC_GRU_HIDDEN + j] + r_g * gh[2 * VC_GRU_HIDDEN + j]);
            h[j] = (1.0f - z_g) * n_g + z_g * h[j];
        }
#endif
    }

    /* 4. Output LayerNorm + FP32 heads */
    float feat[VC_GRU_HIDDEN];
    for (int j = 0; j < VC_GRU_HIDDEN; j++) feat[j] = s->gru_h[1][j];
    vc_layernorm(feat, w->out_ln_w, w->out_ln_b, VC_GRU_HIDDEN, 1e-6f);

    float raw12[12];
    float max_r = -1e30f;
    for (int c = 0; c < 12; c++) {
        float acc = w->cue_b[c] + vc_dot_f32(w->cue_w + c * VC_GRU_HIDDEN, feat, VC_GRU_HIDDEN);
        raw12[c] = acc;
        if (acc > max_r) max_r = acc;
    }
    float sum_e = 0.0f;
    for (int c = 0; c < 12; c++) {
        raw12[c] = vc_expf(raw12[c] - max_r);
        sum_e += raw12[c];
    }
    float inv_se = 1.0f / sum_e;
    float mx_sup_cue = 0.0f;
    float mx_imp_cue = 0.0f;
    float laugh_p = 0.0f;
    const uint32_t imp_mask = s->cfg.suppress_mask & 0x37Eu; /* non-music, non-laughter suppressible cues */
    for (int c = 0; c < VC_N_CLASSES; c++) {
        float p = raw12[c + 2] * inv_se;
        if (p < 1e-6f) p = 1e-6f;
        if (p > 1.0f - 1e-6f) p = 1.0f - 1e-6f;
        if (cue_probs10) cue_probs10[c] = p;
        if (c == VC_CLS_LAUGHTER) laugh_p = p;
        if ((s->cfg.suppress_mask & (1u << (uint32_t)c)) && p > mx_sup_cue) mx_sup_cue = p;
        if ((imp_mask & (1u << (uint32_t)c)) && p > mx_imp_cue) mx_imp_cue = p;
    }

    float sp_logit = w->aux_b[1] + vc_dot_f32(w->aux_w + VC_GRU_HIDDEN, feat, VC_GRU_HIDDEN);
    float sp = vc_sigmoidf(sp_logit);
    if (speech_prob_out) *speech_prob_out = sp;

    /* 5. Two-stage post-cue reset: Stage 1 (160ms silence -> GRU-only) + Stage 2 (500ms quiet -> full reset) */
    if (s->cfg.idle_reset_frames > 0) {
        if (mx_imp_cue >= 0.35f && laugh_p < 0.25f) {
            s->imp_cue_seen = 1;
        } else if (sp >= 0.75f && mx_imp_cue < 0.08f) {
            s->imp_cue_seen = 0;
        }
        if (mx_sup_cue >= 0.25f && laugh_p < 0.25f) {
            s->cue_seen = 1;
            s->idle_quiet_run = 0;
        } else if (s->cue_seen && mx_sup_cue < 0.05f && sp < 0.15f) {
            s->idle_quiet_run++;
            if (s->idle_quiet_run >= s->cfg.idle_reset_frames) {
                vc_reset_model_state(s);
            }
        } else {
            s->idle_quiet_run = 0;
        }
    }
}

VC_API void vc_stream_step_pcm(
    vc_stream_t *s, const float *pcm320, float *cue_probs10, float *speech_prob_out
) {
    if (!s || !s->w || !pcm320) return;
    float sum_sq = 0.0f;
    for (int i = 0; i < VC_CHUNK_SAMPLES; i++) {
        float x = pcm320[i];
        if (!(x == x) || x < -1e6f || x > 1e6f) x = 0.0f;
        sum_sq += x * x;
    }
    float rms2 = sum_sq * (1.0f / (float)VC_CHUNK_SAMPLES);
    s->last_pcm_rms2 = rms2;

    /* Stage-1 physical-silence GRU reset: 8 frames (160 ms) at rms < 0.005 (-46 dBFS) clears recurrent latch only. */
    if (s->cfg.idle_reset_frames > 0) {
        if (s->imp_cue_seen && rms2 < 2.5e-5f) {
            if (s->sil_quiet_run < 255) s->sil_quiet_run++;
            if (s->sil_quiet_run >= 8) {
                vc_zero(s->gru_h, sizeof(s->gru_h));
                s->imp_cue_seen = 0;
                s->sil_quiet_run = 0;
            }
        } else {
            s->sil_quiet_run = 0;
        }
    }

    float mel160[160];
    vc_stream_extract_mel(s, pcm320, mel160);
    vc_stream_step_mel(s, mel160, cue_probs10, speech_prob_out);
}

VC_API void vc_stream_flush(vc_stream_t *s, float *cue_probs_2x10, float *speech_probs_2) {
    if (!s || !s->w) return;
    float zero_mel[160];
    vc_zero(zero_mel, sizeof(zero_mel));
    for (int i = 0; i < VC_LOOKAHEAD; i++) {
        vc_stream_step_mel(
            s, zero_mel,
            cue_probs_2x10 ? (cue_probs_2x10 + i * VC_N_CLASSES) : NULL,
            speech_probs_2 ? (speech_probs_2 + i) : NULL
        );
    }
}

VC_API void vc_stream_step_gate(
    vc_stream_t *s, const float *pcm320, float vad_prob, vc_gate_result_t *out
) {
    if (!s || !s->w || !pcm320) return;
    float cues[VC_N_CLASSES];
    float sp = 0.0f;
    vc_stream_step_pcm(s, pcm320, cues, &sp);

    /* Two-stage physical-silence-armed 40 ms (2-chunk) fresh speech-onset hysteresis */
    int any_strong = 0;
    for (int c = 0; c < VC_N_CLASSES; c++) {
        if (!(s->cfg.suppress_mask & (1u << (uint32_t)c))) continue;
        float strong = (c == VC_CLS_MUSIC_SINGING) ? 0.35f : 0.18f;
        if (cues[c] >= strong) {
            any_strong = 1;
            break;
        }
    }
    if (s->last_pcm_rms2 < 1.44e-4f) {
        if (s->onset_quiet_run < 255) s->onset_quiet_run++;
        s->onset_loud_ns_run = 0;
        s->onset_rem = 0;
        if (s->onset_quiet_run >= 4 && !any_strong) s->onset_armed = 1;
    } else {
        s->onset_quiet_run = 0;
        if (s->onset_armed) {
            if (any_strong) {
                s->onset_armed = 0;
                s->onset_rem = 0;
            } else if (sp >= 0.50f) {
                s->onset_rem = 2;
                s->onset_armed = 0;
                s->onset_loud_ns_run = 0;
            } else if (s->last_pcm_rms2 >= 6.25e-4f) {
                if (s->onset_loud_ns_run < 255) s->onset_loud_ns_run++;
                if (s->onset_loud_ns_run >= 2) s->onset_armed = 0;
            }
        } else if (s->onset_rem > 0) {
            s->onset_rem--;
        }
    }

    const int is_c1 = (s->onset_rem == 2);
    const int is_c2 = (s->onset_rem == 1);
    const int sp_rising = (sp > s->prev_sp + 0.03f);
    const int sp_rel = (sp >= 0.75f);
    const int sp_hi_rel = (sp >= 0.84f);

    int slot = s->gate_hist_pos;
    for (int c = 0; c < VC_N_CLASSES; c++) {
        float v = cues[c];
        if (s->cfg.suppress_mask & (1u << (uint32_t)c)) {
            float th = s->cfg.class_thresholds[c];
            if (v >= th) {
                int defer = 0;
                if (is_c1) {
                    float strong = (c == VC_CLS_MUSIC_SINGING) ? 0.35f : 0.18f;
                    if (sp >= 0.50f && v < strong) defer = 1;
                } else if (is_c2 && c == VC_CLS_MUSIC_SINGING) {
                    if (sp >= 0.68f && sp_rising && v < 0.35f) defer = 1;
                }
                s->gate_hist[slot][c] = defer ? 0.0f : v;
            } else {
                if ((sp_rel && v < th * 0.50f) || (sp_hi_rel && c != VC_CLS_MUSIC_SINGING)) {
                    for (int k = 0; k < 6; k++) s->gate_hist[k][c] = 0.0f;
                }
                s->gate_hist[slot][c] = v;
            }
        } else {
            s->gate_hist[slot][c] = v;
        }
    }
    s->gate_hist_pos = (slot + 1) % 6;
    if (s->gate_hist_len < 6) s->gate_hist_len++;

    float eff[VC_N_CLASSES];
    for (int c = 0; c < VC_N_CLASSES; c++) {
        int h = (int)s->cfg.class_hangover[c];
        if (h < 1) h = 1;
        if (h > s->gate_hist_len) h = s->gate_hist_len;
        float mx = 0.0f;
        for (int k = 0; k < h; k++) {
            int idx = (slot - k + 6) % 6;
            float v = s->gate_hist[idx][c];
            if (v > mx) mx = v;
        }
        eff[c] = mx;
    }

    int32_t sup_cls = -1;
    float sup_prob = 0.0f;
    if (s->cfg.suppress_mask != 0u) {
        const int sp_override = (s->cfg.speech_override_threshold > 0.0f &&
                                 sp >= s->cfg.speech_override_threshold);
        float best_margin = -1.0f;
        for (int c = 0; c < VC_N_CLASSES; c++) {
            uint32_t bit = 1u << (uint32_t)c;
            if (!(s->cfg.suppress_mask & bit)) continue;
            if (sp_override && (s->cfg.speech_override_mask & bit)) continue;
            float th = s->cfg.class_thresholds[c];
            float v = eff[c];
            if (v >= th && (v - th) > best_margin) {
                best_margin = v - th;
                sup_cls = c;
                sup_prob = v;
            }
        }

        if (sup_cls < 0 && s->cfg.speech_confirm_threshold > 0.0f && sp < s->cfg.speech_confirm_threshold) {
            float other_max_eff = 0.0f;
            for (int c = 1; c < VC_N_CLASSES; c++) {
                if (eff[c] > other_max_eff) other_max_eff = eff[c];
            }
            int dom_laughter = 0;
            if (!(s->cfg.suppress_mask & 1u) && cues[0] >= 0.55f && cues[0] > other_max_eff * 2.5f) {
                dom_laughter = 1;
            }
            int onset_c1_confirm = (is_c1 && sp >= 0.50f);
            if (!dom_laughter && !onset_c1_confirm) {
                sup_cls = 10;
                sup_prob = (1.0f - sp) > 0.0f ? (1.0f - sp) : 0.0f;
                float best_c = 0.02f;
                for (int c = 0; c < VC_N_CLASSES; c++) {
                    if ((s->cfg.suppress_mask & (1u << (uint32_t)c)) && eff[c] >= best_c) {
                        best_c = eff[c];
                        sup_cls = c;
                        sup_prob = best_c;
                    }
                }
            }
        }
    }
    s->prev_sp = sp;

    if (out) {
        out->allow_barge_in = (vad_prob >= s->cfg.vad_threshold && sup_cls < 0) ? 1 : 0;
        out->suppressing_class = sup_cls;
        out->suppressing_prob = sup_prob;
        out->speech_prob = sp;
        for (int c = 0; c < VC_N_CLASSES; c++) {
            out->cue_probs[c] = cues[c];
            out->effective_probs[c] = eff[c];
        }
    }
}

/* --- Freestanding WASM-SIMD128 Zero-Alloc Bridge --- */

#if defined(__wasm__)
extern unsigned char __heap_base;
static uintptr_t g_wasm_heap = 0;
static vc_weights_t g_wasm_weights;
static int g_wasm_weights_ready = 0;
static float g_wasm_pcm[VC_CHUNK_SAMPLES];
static vc_gate_result_t g_wasm_out;

VC_WASM_API uint32_t vc_wasm_alloc(uint32_t bytes) {
    if (g_wasm_heap == 0) {
        g_wasm_heap = ((uintptr_t)&__heap_base + 63u) & ~(uintptr_t)63u;
    }
    if (g_wasm_heap > (uintptr_t)UINT32_MAX - 63u) return 0;
    uintptr_t ptr = (g_wasm_heap + 63u) & ~(uintptr_t)63u;
    if ((uintptr_t)bytes > (uintptr_t)UINT32_MAX - ptr) return 0;
    uintptr_t end = ptr + (uintptr_t)bytes;
    uintptr_t cur_bytes = (uintptr_t)__builtin_wasm_memory_size(0) * 65536u;
    if (end > cur_bytes) {
        size_t need_pages = (size_t)((end - cur_bytes + 65535u) / 65536u);
        if (__builtin_wasm_memory_grow(0, need_pages) == (size_t)-1) return 0;
    }
    g_wasm_heap = end;
    return (uint32_t)ptr;
}

VC_WASM_API uint32_t vc_wasm_heap_used(void) {
    if (g_wasm_heap == 0) return 0;
    return (uint32_t)(g_wasm_heap - (uintptr_t)&__heap_base);
}

VC_WASM_API int32_t vc_wasm_init_weights(uint32_t buf_ptr, uint32_t buf_len) {
    uintptr_t mem_bytes = (uintptr_t)__builtin_wasm_memory_size(0) * 65536u;
    if (buf_ptr == 0 || (uintptr_t)buf_ptr > mem_bytes || (uintptr_t)buf_len > mem_bytes - (uintptr_t)buf_ptr) {
        g_wasm_weights_ready = 0;
        return -1;
    }
    int rc = vc_weights_init(&g_wasm_weights, (const void *)(uintptr_t)buf_ptr, (size_t)buf_len);
    g_wasm_weights_ready = (rc == 0);
    return (int32_t)rc;
}

VC_WASM_API uint32_t vc_wasm_create_stream(void) {
    if (!g_wasm_weights_ready) return 0;
    size_t sz = vc_stream_size(&g_wasm_weights);
    uint32_t ptr = vc_wasm_alloc((uint32_t)sz);
    if (ptr == 0) return 0;
    if (vc_stream_init((vc_stream_t *)(uintptr_t)ptr, &g_wasm_weights, NULL) != 0) return 0;
    return ptr;
}

VC_WASM_API void vc_wasm_reset(uint32_t stream_ptr) {
    if (!stream_ptr) return;
    vc_stream_reset((vc_stream_t *)(uintptr_t)stream_ptr);
}

VC_WASM_API void vc_wasm_set_idle_reset(uint32_t stream_ptr, int32_t frames) {
    if (!stream_ptr) return;
    vc_stream_set_idle_reset((vc_stream_t *)(uintptr_t)stream_ptr, (int)frames);
}

VC_WASM_API uint32_t vc_wasm_pcm_ptr(void) {
    return (uint32_t)(uintptr_t)g_wasm_pcm;
}

VC_WASM_API uint32_t vc_wasm_out_ptr(void) {
    return (uint32_t)(uintptr_t)&g_wasm_out;
}

VC_WASM_API int32_t vc_wasm_step_gate(uint32_t stream_ptr, float vad_prob) {
    if (!stream_ptr) return 0;
    vc_stream_step_gate((vc_stream_t *)(uintptr_t)stream_ptr, g_wasm_pcm, vad_prob, &g_wasm_out);
    return g_wasm_out.allow_barge_in;
}

VC_WASM_API void vc_wasm_step_pcm(uint32_t stream_ptr) {
    if (!stream_ptr) return;
    vc_stream_step_pcm((vc_stream_t *)(uintptr_t)stream_ptr, g_wasm_pcm, g_wasm_out.cue_probs, &g_wasm_out.speech_prob);
}

VC_WASM_API void vc_wasm_flush(uint32_t stream_ptr, uint32_t cues_20_ptr, uint32_t sp_2_ptr) {
    if (!stream_ptr) return;
    uintptr_t mem_bytes = (uintptr_t)__builtin_wasm_memory_size(0) * 65536u;
    float *c_ptr = NULL;
    float *s_ptr = NULL;
    if (cues_20_ptr && (uintptr_t)cues_20_ptr <= mem_bytes && 20u * sizeof(float) <= mem_bytes - (uintptr_t)cues_20_ptr) {
        c_ptr = (float *)(uintptr_t)cues_20_ptr;
    }
    if (sp_2_ptr && (uintptr_t)sp_2_ptr <= mem_bytes && 2u * sizeof(float) <= mem_bytes - (uintptr_t)sp_2_ptr) {
        s_ptr = (float *)(uintptr_t)sp_2_ptr;
    }
    vc_stream_flush((vc_stream_t *)(uintptr_t)stream_ptr, c_ptr, s_ptr);
}
#endif
