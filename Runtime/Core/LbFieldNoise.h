#pragma once

#include "liberafx/math/LbFloatPolicy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#if !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__SSE2__) || defined(_M_X64))
#include <emmintrin.h>
#elif !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__aarch64__) || defined(__arm64__))
#include <arm_neon.h>
#endif

// Procedural Field noise (docs/design/field-kinds.md) and the CPU noise nodes (#166): the CPU twin of the gradient, FBM and curl noise in
// Runtime/Shared/Shaders/WorldField/WorldField.lsl (itself a copy of GpuSupport.lsl's, so Fluid shaders that
// import WorldField.lsl without GpuSupport.lsl have it too). Float arithmetic, as on the GPU.
namespace liberafx::world_field::noise
{
using Float3 = std::array<float, 3>;
using Float4 = std::array<float, 4>; // value, gradient xyz

inline std::uint32_t hash(std::uint32_t x) noexcept
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}

inline Float3 latticeGradient(std::int32_t x, std::int32_t y, std::int32_t z, std::uint32_t seed) noexcept
{
    const auto h = hash(static_cast<std::uint32_t>(x) ^ hash(static_cast<std::uint32_t>(y) ^ 0x9e3779b9u) ^
                        hash(static_cast<std::uint32_t>(z) ^ 0x85ebca6bu) ^ hash(seed));
    const auto direction = h % 6u;
    const auto sign = (direction & 1u) == 0u ? 1.0f : -1.0f;
    if (direction < 2u) return {sign, 0, 0};
    if (direction < 4u) return {0, sign, 0};
    return {0, 0, sign};
}

inline bool domain(const Float3 &p) noexcept
{
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) &&
           std::max(std::max(std::abs(p[0]), std::abs(p[1])), std::abs(p[2])) <= 1048576.0f;
}

// #292: the eight lattice corners around one point, shared by every seed read there. The gradient of a corner is one
// of six axis directions, so its dot product with the offset is one of six signed offsets (looked up), and its other two
// gradient lanes are zero. Leaving out the products with those zeros can only change the sign of a zero term, and no
// sum sees that: each starts at +0 and adding a zero of either sign never turns it into -0. Every other operation and
// its order is that of WorldField.lsl, so the bits are too. This needs no fused multiply-add (LbFloatPolicy.h).
struct Lattice final
{
    // Per corner: the hash of its position, the six signed offsets, and {weight, its derivative in x, y, z}.
    std::uint32_t position[8];
    float offset[8][6];
    alignas(16) float weight[8][4];
};

// p must be inside domain().
inline void lattice(const Float3 &p, Lattice &out) noexcept
{
    float w[3][2], d[3][2], r[3][2];
    std::int32_t cell[3];
    for (auto k = 0; k < 3; ++k)
    {
        const auto base = std::floor(p[k]);
        const auto f = p[k] - base;
        cell[k] = static_cast<std::int32_t>(base);
        const auto t = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
        const auto dt = 30.0f * f * f * (f - 1.0f) * (f - 1.0f);
        w[k][0] = 1.0f - t;
        w[k][1] = t;
        d[k][0] = -dt;
        d[k][1] = dt;
        r[k][0] = f - 0.0f;
        r[k][1] = f - 1.0f;
    }
    std::uint32_t hy[2], hz[2];
    for (auto o = 0; o < 2; ++o)
    {
        hy[o] = hash(static_cast<std::uint32_t>(cell[1] + o) ^ 0x9e3779b9u);
        hz[o] = hash(static_cast<std::uint32_t>(cell[2] + o) ^ 0x85ebca6bu);
    }
    for (auto corner = 0; corner < 8; ++corner)
    {
        const auto x = corner & 1, y = (corner >> 1) & 1, z = (corner >> 2) & 1;
        out.position[corner] = static_cast<std::uint32_t>(cell[0] + x) ^ hy[y] ^ hz[z];
        out.offset[corner][0] = r[0][x];
        out.offset[corner][1] = -r[0][x];
        out.offset[corner][2] = r[1][y];
        out.offset[corner][3] = -r[1][y];
        out.offset[corner][4] = r[2][z];
        out.offset[corner][5] = -r[2][z];
        out.weight[corner][0] = w[0][x] * w[1][y] * w[2][z];
        out.weight[corner][1] = d[0][x] * w[1][y] * w[2][z];
        out.weight[corner][2] = w[0][x] * d[1][y] * w[2][z];
        out.weight[corner][3] = w[0][x] * w[1][y] * d[2][z];
    }
}

// The noise value of one seed at the lattice point, without its gradient.
inline float latticeValue(const Lattice &at, std::uint32_t seed) noexcept
{
    const auto hashedSeed = hash(seed);
    auto value = 0.0f;
    for (auto corner = 0; corner < 8; ++corner)
        value += at.weight[corner][0] * at.offset[corner][hash(at.position[corner] ^ hashedSeed) % 6u];
    return value;
}

// latticeGradient()'s six directions as {0, gradient xyz}.
alignas(16) inline constexpr float kLbLatticeDirections[6][4] = {{0, 1, 0, 0},  {0, -1, 0, 0}, {0, 0, 1, 0},
                                                                 {0, 0, -1, 0}, {0, 0, 0, 1},  {0, 0, 0, -1}};

// The noise value and gradient of one seed at the lattice point.
inline Float4 latticeDerivative(const Lattice &at, std::uint32_t seed) noexcept
{
    const auto hashedSeed = hash(seed);
    Float4 out;
#if !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__SSE2__) || defined(_M_X64))
    auto sum = _mm_setzero_ps();
    for (auto corner = 0; corner < 8; ++corner)
    {
        const auto direction = hash(at.position[corner] ^ hashedSeed) % 6u;
        const auto weight = _mm_load_ps(at.weight[corner]);
        const auto along = _mm_mul_ps(_mm_shuffle_ps(weight, weight, 0), _mm_load_ps(kLbLatticeDirections[direction]));
        sum = _mm_add_ps(sum, _mm_add_ps(along, _mm_mul_ps(_mm_set1_ps(at.offset[corner][direction]), weight)));
    }
    _mm_storeu_ps(out.data(), sum);
#elif !defined(LIBERAFX_MATH_FORCE_SCALAR) && (defined(__aarch64__) || defined(__arm64__))
    auto sum = vdupq_n_f32(0.0f);
    for (auto corner = 0; corner < 8; ++corner)
    {
        const auto direction = hash(at.position[corner] ^ hashedSeed) % 6u;
        const auto weight = vld1q_f32(at.weight[corner]);
        const auto along = vmulq_f32(vdupq_laneq_f32(weight, 0), vld1q_f32(kLbLatticeDirections[direction]));
        sum = vaddq_f32(sum, vaddq_f32(along, vmulq_f32(vdupq_n_f32(at.offset[corner][direction]), weight)));
    }
    vst1q_f32(out.data(), sum);
#else
    out = {0, 0, 0, 0};
    for (auto corner = 0; corner < 8; ++corner)
    {
        const auto direction = hash(at.position[corner] ^ hashedSeed) % 6u;
        const auto *weight = at.weight[corner];
        const auto value = at.offset[corner][direction];
        for (auto k = 0; k < 4; ++k) out[k] += weight[0] * kLbLatticeDirections[direction][k] + value * weight[k];
    }
#endif
    return out;
}

inline Float4 gradientDerivative(const Float3 &p, std::uint32_t seed) noexcept
{
    if (!domain(p)) return {0, 0, 0, 0};
    Lattice at;
    lattice(p, at);
    return latticeDerivative(at, seed);
}

inline bool fractalDomain(const Float3 &p, std::int32_t octaves, float gain) noexcept
{
    if (octaves < 1 || octaves > 8 || !std::isfinite(gain) || gain < 0.0f || gain > 1.0f || !domain(p)) return false;
    const auto highest = static_cast<float>(1u << static_cast<std::uint32_t>(octaves - 1));
    return std::max(std::max(std::abs(p[0]), std::abs(p[1])), std::abs(p[2])) <= 1048576.0f / highest;
}

inline Float4 fbmDerivative(const Float3 &p, std::uint32_t seed, std::int32_t octaves, float gain) noexcept
{
    if (!fractalDomain(p, octaves, gain)) return {0, 0, 0, 0};
    auto value = 0.0f, amplitude = 1.0f, frequency = 1.0f, weight = 0.0f;
    Float3 gradient{};
    for (auto octave = 0; octave < octaves; ++octave)
    {
        const auto n = gradientDerivative({p[0] * frequency, p[1] * frequency, p[2] * frequency},
                                          hash(seed ^ static_cast<std::uint32_t>(octave)));
        value += amplitude * n[0];
        for (auto k = 0; k < 3; ++k) gradient[k] += amplitude * frequency * n[1 + k];
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    return {value / weight, gradient[0] / weight, gradient[1] / weight, gradient[2] / weight};
}

inline float fbm(const Float3 &p, std::uint32_t seed, std::int32_t octaves, float gain) noexcept
{
    if (!fractalDomain(p, octaves, gain)) return 0.0f;
    auto value = 0.0f, amplitude = 1.0f, frequency = 1.0f, weight = 0.0f;
    Lattice at;
    for (auto octave = 0; octave < octaves; ++octave)
    {
        lattice({p[0] * frequency, p[1] * frequency, p[2] * frequency}, at);
        value += amplitude * latticeValue(at, hash(seed ^ static_cast<std::uint32_t>(octave)));
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    return std::clamp(value / weight, -1.0f, 1.0f);
}

inline float gradient(const Float3 &p, std::uint32_t seed) noexcept
{
    if (!domain(p)) return 0.0f;
    Lattice at;
    lattice(p, at);
    return std::clamp(latticeValue(at, seed), -1.0f, 1.0f);
}

// Weighted absolute gradient noise, 0..1 (GpuSupport.lsl LiberaGpuTurbulence).
inline float turbulence(const Float3 &p, std::uint32_t seed, std::int32_t octaves, float gain) noexcept
{
    if (!fractalDomain(p, octaves, gain)) return 0.0f;
    auto value = 0.0f, amplitude = 1.0f, frequency = 1.0f, weight = 0.0f;
    Lattice at;
    for (auto octave = 0; octave < octaves; ++octave)
    {
        lattice({p[0] * frequency, p[1] * frequency, p[2] * frequency}, at);
        value += amplitude * std::abs(latticeValue(at, hash(seed ^ static_cast<std::uint32_t>(octave))));
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    return std::clamp(value / weight, 0.0f, 1.0f);
}

// #270, #292: the gradients of three FBMs (one per seed) and, when value is given, the value of a fourth (valueSeed),
// octave by octave in one lattice walk: the cell, the fade weights and the position hashes are computed once.
// Bit-identical to fbmDerivative(p, seeds[lane], octaves, gain) and fbm(p, valueSeed, octaves, gain).
inline void fbmGradients3(const Float3 &p, const std::uint32_t seeds[3], std::int32_t octaves, float gain, Float4 out[3],
                          float &weight, std::uint32_t valueSeed = 0, float *value = nullptr) noexcept
{
    auto amplitude = 1.0f, frequency = 1.0f, valueSum = 0.0f;
    weight = 0.0f;
    for (auto lane = 0; lane < 3; ++lane) out[lane] = {0, 0, 0, 0};
    Lattice at;
    for (auto octave = 0; octave < octaves; ++octave)
    {
        lattice({p[0] * frequency, p[1] * frequency, p[2] * frequency}, at);
        const auto scale = amplitude * frequency;
        for (auto lane = 0; lane < 3; ++lane)
        {
            const auto n = latticeDerivative(at, hash(seeds[lane] ^ static_cast<std::uint32_t>(octave)));
            out[lane][0] += amplitude * n[0];
            for (auto k = 1; k < 4; ++k) out[lane][k] += scale * n[k];
        }
        if (value) valueSum += amplitude * latticeValue(at, hash(valueSeed ^ static_cast<std::uint32_t>(octave)));
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    for (auto lane = 0; lane < 3; ++lane)
        for (auto &component : out[lane]) component = component / weight;
    if (value) *value = std::clamp(valueSum / weight, -1.0f, 1.0f);
}

// Curl noise; with value also fbm(p, valueSeed, octaves, gain) from the same lattice walk.
inline Float3 curl(const Float3 &p, std::uint32_t seed, std::int32_t octaves, float gain, std::uint32_t valueSeed = 0,
                   float *value = nullptr) noexcept
{
    if (!fractalDomain(p, octaves, gain))
    {
        if (value) *value = 0.0f;
        return {0, 0, 0};
    }
    const std::uint32_t seeds[3] = {hash(seed ^ 0xa511e9b3u), hash(seed ^ 0x63d83595u), hash(seed ^ 0xb8d4c729u)};
    Float4 derivative[3];
    auto weight = 0.0f;
    fbmGradients3(p, seeds, octaves, gain, derivative, weight, valueSeed, value);
    const auto &dx = derivative[0], &dy = derivative[1], &dz = derivative[2];
    auto frequencyWeight = 0.0f, amplitude = 1.0f, frequency = 1.0f;
    for (auto octave = 0; octave < octaves; ++octave)
    {
        frequencyWeight += amplitude * frequency * amplitude * frequency;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    // RMS near 0.5 for every octave count and gain (see GpuSupport.lsl LiberaGpuCurlNoise).
    const auto scale = 0.4f * weight / std::sqrt(frequencyWeight);
    // dx.yzw = gradient: [1]=x, [2]=y, [3]=z.
    return {(dz[2] - dy[3]) * scale, (dx[3] - dz[1]) * scale, (dy[1] - dx[2]) * scale};
}
} // namespace liberafx::world_field::noise
