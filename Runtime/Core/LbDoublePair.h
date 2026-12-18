#pragma once

#include "liberafx/math/LbFloatPolicy.h"

#include <algorithm>
#include <cmath>

#if !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__SSE2__) || defined(_M_X64))
#include <emmintrin.h>
#elif !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__aarch64__) || defined(__arm64__))
#include <arm_neon.h>
#endif

// #292: two doubles evaluated side by side. A formula written as a template over double and DoublePair has one source,
// and each lane takes exactly the IEEE operations the double version takes, so its bits are the same. maxOf, minOf
// and clampOf pick like std::max, std::min and std::clamp, also for equal values (zeros of either sign) and NaN.
namespace liberafx::math
{
struct DoublePair final
{
#if !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__SSE2__) || defined(_M_X64))
    __m128d v;
    DoublePair() noexcept : v(_mm_setzero_pd()) {}
    DoublePair(double both) noexcept : v(_mm_set1_pd(both)) {}
    DoublePair(double first, double second) noexcept : v(_mm_set_pd(second, first)) {}
    explicit DoublePair(__m128d value) noexcept : v(value) {}
    double first() const noexcept { return _mm_cvtsd_f64(v); }
    double second() const noexcept { return _mm_cvtsd_f64(_mm_unpackhi_pd(v, v)); }
    friend DoublePair operator+(DoublePair a, DoublePair b) noexcept { return DoublePair(_mm_add_pd(a.v, b.v)); }
    friend DoublePair operator-(DoublePair a, DoublePair b) noexcept { return DoublePair(_mm_sub_pd(a.v, b.v)); }
    friend DoublePair operator*(DoublePair a, DoublePair b) noexcept { return DoublePair(_mm_mul_pd(a.v, b.v)); }
    friend DoublePair operator/(DoublePair a, DoublePair b) noexcept { return DoublePair(_mm_div_pd(a.v, b.v)); }
    friend DoublePair operator-(DoublePair a) noexcept { return DoublePair(_mm_xor_pd(a.v, _mm_set1_pd(-0.0))); }
    friend DoublePair absOf(DoublePair a) noexcept { return DoublePair(_mm_andnot_pd(_mm_set1_pd(-0.0), a.v)); }
    friend DoublePair sqrtOf(DoublePair a) noexcept { return DoublePair(_mm_sqrt_pd(a.v)); }
    // maxpd(x, y) is x > y ? x : y, and minpd(x, y) is x < y ? x : y.
    friend DoublePair maxOf(DoublePair a, DoublePair b) noexcept { return DoublePair(_mm_max_pd(b.v, a.v)); }
    friend DoublePair minOf(DoublePair a, DoublePair b) noexcept { return DoublePair(_mm_min_pd(b.v, a.v)); }
    // Bit 0: the first a > b; bit 1: the second.
    friend int greater(DoublePair a, DoublePair b) noexcept { return _mm_movemask_pd(_mm_cmpgt_pd(a.v, b.v)); }
#elif !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__aarch64__) || defined(__arm64__))
    float64x2_t v;
    DoublePair() noexcept : v(vdupq_n_f64(0)) {}
    DoublePair(double both) noexcept : v(vdupq_n_f64(both)) {}
    DoublePair(double first, double second) noexcept : v(vsetq_lane_f64(second, vdupq_n_f64(first), 1)) {}
    explicit DoublePair(float64x2_t value) noexcept : v(value) {}
    double first() const noexcept { return vgetq_lane_f64(v, 0); }
    double second() const noexcept { return vgetq_lane_f64(v, 1); }
    friend DoublePair operator+(DoublePair a, DoublePair b) noexcept { return DoublePair(vaddq_f64(a.v, b.v)); }
    friend DoublePair operator-(DoublePair a, DoublePair b) noexcept { return DoublePair(vsubq_f64(a.v, b.v)); }
    friend DoublePair operator*(DoublePair a, DoublePair b) noexcept { return DoublePair(vmulq_f64(a.v, b.v)); }
    friend DoublePair operator/(DoublePair a, DoublePair b) noexcept { return DoublePair(vdivq_f64(a.v, b.v)); }
    friend DoublePair operator-(DoublePair a) noexcept { return DoublePair(vnegq_f64(a.v)); }
    friend DoublePair absOf(DoublePair a) noexcept { return DoublePair(vabsq_f64(a.v)); }
    friend DoublePair sqrtOf(DoublePair a) noexcept { return DoublePair(vsqrtq_f64(a.v)); }
    // Not vmaxq / vminq: they order the zeros and propagate NaN.
    friend DoublePair maxOf(DoublePair a, DoublePair b) noexcept { return DoublePair(vbslq_f64(vcgtq_f64(b.v, a.v), b.v, a.v)); }
    friend DoublePair minOf(DoublePair a, DoublePair b) noexcept { return DoublePair(vbslq_f64(vcltq_f64(b.v, a.v), b.v, a.v)); }
    friend int greater(DoublePair a, DoublePair b) noexcept { return (a.first() > b.first() ? 1 : 0) | (a.second() > b.second() ? 2 : 0); }
#else
    double v[2];
    DoublePair() noexcept : v{0, 0} {}
    DoublePair(double both) noexcept : v{both, both} {}
    DoublePair(double first, double second) noexcept : v{first, second} {}
    double first() const noexcept { return v[0]; }
    double second() const noexcept { return v[1]; }
    friend DoublePair operator+(DoublePair a, DoublePair b) noexcept { return {a.v[0] + b.v[0], a.v[1] + b.v[1]}; }
    friend DoublePair operator-(DoublePair a, DoublePair b) noexcept { return {a.v[0] - b.v[0], a.v[1] - b.v[1]}; }
    friend DoublePair operator*(DoublePair a, DoublePair b) noexcept { return {a.v[0] * b.v[0], a.v[1] * b.v[1]}; }
    friend DoublePair operator/(DoublePair a, DoublePair b) noexcept { return {a.v[0] / b.v[0], a.v[1] / b.v[1]}; }
    friend DoublePair operator-(DoublePair a) noexcept { return {-a.v[0], -a.v[1]}; }
    friend DoublePair absOf(DoublePair a) noexcept { return {std::abs(a.v[0]), std::abs(a.v[1])}; }
    friend DoublePair sqrtOf(DoublePair a) noexcept { return {std::sqrt(a.v[0]), std::sqrt(a.v[1])}; }
    friend DoublePair maxOf(DoublePair a, DoublePair b) noexcept { return {std::max(a.v[0], b.v[0]), std::max(a.v[1], b.v[1])}; }
    friend DoublePair minOf(DoublePair a, DoublePair b) noexcept { return {std::min(a.v[0], b.v[0]), std::min(a.v[1], b.v[1])}; }
    friend int greater(DoublePair a, DoublePair b) noexcept { return (a.v[0] > b.v[0] ? 1 : 0) | (a.v[1] > b.v[1] ? 2 : 0); }
#endif
};

inline double absOf(double a) noexcept { return std::abs(a); }
inline double sqrtOf(double a) noexcept { return std::sqrt(a); }
inline double maxOf(double a, double b) noexcept { return std::max(a, b); }
inline double minOf(double a, double b) noexcept { return std::min(a, b); }
// low <= high.
template <typename Value> Value clampOf(Value value, Value low, Value high) noexcept { return minOf(maxOf(value, low), high); }
} // namespace liberafx::math
