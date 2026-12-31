#pragma once

#include "LbFloatPolicy.h"

#include <cmath>

#if !defined(LIBERAFX_MATH_FORCE_SCALAR) && \
    (defined(_M_ARM64) || defined(__aarch64__) || defined(__arm64__))
#define LIBERAFX_FLOAT4_NEON 1
#if defined(_MSC_VER) && !defined(__clang__)
#include <arm64_neon.h>
#else
#include <arm_neon.h>
#endif
#elif !defined(LIBERAFX_MATH_FORCE_SCALAR) && \
    (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#define LIBERAFX_FLOAT4_SSE2 1
#include <emmintrin.h>
#endif

namespace liberafx::math {

// Four floats at once. Each operation gives the bits of the same operation on single floats, on every platform.
struct Float4 {
#if defined(LIBERAFX_FLOAT4_SSE2)
    __m128 v;
    static Float4 load(const float* from) { return {_mm_loadu_ps(from)}; }
    static Float4 all(float value) { return {_mm_set1_ps(value)}; }
    void store(float* to) const { _mm_storeu_ps(to, v); }
    friend Float4 operator+(Float4 a, Float4 b) { return {_mm_add_ps(a.v, b.v)}; }
    friend Float4 operator-(Float4 a, Float4 b) { return {_mm_sub_ps(a.v, b.v)}; }
    friend Float4 operator*(Float4 a, Float4 b) { return {_mm_mul_ps(a.v, b.v)}; }
    // a < b ? a : b and a > b ? a : b, so b where one of them is NaN; 1 where a < b, else 0; and without its sign.
    static Float4 lower(Float4 a, Float4 b) { return {_mm_min_ps(a.v, b.v)}; }
    static Float4 higher(Float4 a, Float4 b) { return {_mm_max_ps(a.v, b.v)}; }
    static Float4 less(Float4 a, Float4 b) { return {_mm_and_ps(_mm_cmplt_ps(a.v, b.v), _mm_set1_ps(1.0f))}; }
    Float4 magnitude() const { return {_mm_andnot_ps(_mm_set1_ps(-0.0f), v)}; }
    // The value where it is above 0, else 0 (also for NaN).
    Float4 positive() const { return {_mm_and_ps(v, _mm_cmpgt_ps(v, _mm_setzero_ps()))}; }
#elif defined(LIBERAFX_FLOAT4_NEON)
    float32x4_t v;
    static Float4 load(const float* from) { return {vld1q_f32(from)}; }
    static Float4 all(float value) { return {vdupq_n_f32(value)}; }
    void store(float* to) const { vst1q_f32(to, v); }
    friend Float4 operator+(Float4 a, Float4 b) { return {vaddq_f32(a.v, b.v)}; }
    friend Float4 operator-(Float4 a, Float4 b) { return {vsubq_f32(a.v, b.v)}; }
    friend Float4 operator*(Float4 a, Float4 b) { return {vmulq_f32(a.v, b.v)}; }
    static Float4 lower(Float4 a, Float4 b) { return {vbslq_f32(vcltq_f32(a.v, b.v), a.v, b.v)}; }
    static Float4 higher(Float4 a, Float4 b) { return {vbslq_f32(vcgtq_f32(a.v, b.v), a.v, b.v)}; }
    static Float4 less(Float4 a, Float4 b) { return {vbslq_f32(vcltq_f32(a.v, b.v), vdupq_n_f32(1.0f), vdupq_n_f32(0.0f))}; }
    Float4 magnitude() const { return {vabsq_f32(v)}; }
    Float4 positive() const { return {vbslq_f32(vcgtq_f32(v, vdupq_n_f32(0.0f)), v, vdupq_n_f32(0.0f))}; }
#else
    float v[4];
    static Float4 load(const float* from) { return {{from[0], from[1], from[2], from[3]}}; }
    static Float4 all(float value) { return {{value, value, value, value}}; }
    void store(float* to) const { for (int i = 0; i < 4; ++i) to[i] = v[i]; }
    friend Float4 operator+(Float4 a, Float4 b) { for (int i = 0; i < 4; ++i) a.v[i] += b.v[i]; return a; }
    friend Float4 operator-(Float4 a, Float4 b) { for (int i = 0; i < 4; ++i) a.v[i] -= b.v[i]; return a; }
    friend Float4 operator*(Float4 a, Float4 b) { for (int i = 0; i < 4; ++i) a.v[i] *= b.v[i]; return a; }
    static Float4 lower(Float4 a, Float4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] < b.v[i] ? a.v[i] : b.v[i]; return a; }
    static Float4 higher(Float4 a, Float4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] > b.v[i] ? a.v[i] : b.v[i]; return a; }
    static Float4 less(Float4 a, Float4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] < b.v[i] ? 1.0f : 0.0f; return a; }
    Float4 magnitude() const { Float4 out = *this; for (auto& x : out.v) x = std::fabs(x); return out; }
    Float4 positive() const { Float4 out = *this; for (auto& x : out.v) x = x > 0.0f ? x : 0.0f; return out; }
#endif
};

} // namespace liberafx::math

#undef LIBERAFX_FLOAT4_SSE2
#undef LIBERAFX_FLOAT4_NEON
