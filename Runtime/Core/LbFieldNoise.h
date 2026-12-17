#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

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

inline Float4 gradientDerivative(const Float3 &p, std::uint32_t seed) noexcept
{
    if (!domain(p)) return {0, 0, 0, 0};
    Float3 f{}, t{}, dt{};
    std::int32_t cell[3];
    for (auto k = 0; k < 3; ++k)
    {
        const auto base = std::floor(p[k]);
        f[k] = p[k] - base;
        cell[k] = static_cast<std::int32_t>(base);
        t[k] = f[k] * f[k] * f[k] * (f[k] * (f[k] * 6.0f - 15.0f) + 10.0f);
        dt[k] = 30.0f * f[k] * f[k] * (f[k] - 1.0f) * (f[k] - 1.0f);
    }
    auto value = 0.0f;
    Float3 gradient{};
    for (auto corner = 0; corner < 8; ++corner)
    {
        const std::int32_t o[3] = {corner & 1, (corner >> 1) & 1, (corner >> 2) & 1};
        Float3 w{}, d{};
        for (auto k = 0; k < 3; ++k)
        {
            w[k] = o[k] != 0 ? t[k] : 1.0f - t[k];
            d[k] = o[k] != 0 ? dt[k] : -dt[k];
        }
        const auto g = latticeGradient(cell[0] + o[0], cell[1] + o[1], cell[2] + o[2], seed);
        const auto v = g[0] * (f[0] - static_cast<float>(o[0])) + g[1] * (f[1] - static_cast<float>(o[1])) +
                       g[2] * (f[2] - static_cast<float>(o[2]));
        const auto weight = w[0] * w[1] * w[2];
        value += weight * v;
        gradient[0] += weight * g[0] + v * (d[0] * w[1] * w[2]);
        gradient[1] += weight * g[1] + v * (w[0] * d[1] * w[2]);
        gradient[2] += weight * g[2] + v * (w[0] * w[1] * d[2]);
    }
    return {value, gradient[0], gradient[1], gradient[2]};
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
    return std::clamp(fbmDerivative(p, seed, octaves, gain)[0], -1.0f, 1.0f);
}

inline float gradient(const Float3 &p, std::uint32_t seed) noexcept
{
    return std::clamp(gradientDerivative(p, seed)[0], -1.0f, 1.0f);
}

// Weighted absolute gradient noise, 0..1 (GpuSupport.lsl LiberaGpuTurbulence).
inline float turbulence(const Float3 &p, std::uint32_t seed, std::int32_t octaves, float gain) noexcept
{
    if (!fractalDomain(p, octaves, gain)) return 0.0f;
    auto value = 0.0f, amplitude = 1.0f, frequency = 1.0f, weight = 0.0f;
    for (auto octave = 0; octave < octaves; ++octave)
    {
        const auto n = gradientDerivative({p[0] * frequency, p[1] * frequency, p[2] * frequency},
                                          hash(seed ^ static_cast<std::uint32_t>(octave)));
        value += amplitude * std::abs(n[0]);
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    return std::clamp(value / weight, 0.0f, 1.0f);
}

// #270: the three gradient derivatives curl needs (one FBM per seed) at one point, in one lattice walk. The cell, the
// fade weights and the shared hashes are computed once; each seed's sums take exactly the float operations, in the
// order, gradientDerivative gives it, so every lane is bit-identical to gradientDerivative(p, seeds[lane]).
inline void gradientDerivatives3(const Float3 &p, const std::uint32_t seeds[3], Float4 out[3]) noexcept
{
    if (!domain(p))
    {
        for (auto lane = 0; lane < 3; ++lane) out[lane] = {0, 0, 0, 0};
        return;
    }
    Float3 f{}, t{}, dt{};
    std::int32_t cell[3];
    for (auto k = 0; k < 3; ++k)
    {
        const auto base = std::floor(p[k]);
        f[k] = p[k] - base;
        cell[k] = static_cast<std::int32_t>(base);
        t[k] = f[k] * f[k] * f[k] * (f[k] * (f[k] * 6.0f - 15.0f) + 10.0f);
        dt[k] = 30.0f * f[k] * f[k] * (f[k] - 1.0f) * (f[k] - 1.0f);
    }
    std::uint32_t hy[2], hz[2], hs[3];
    for (auto o = 0; o < 2; ++o)
    {
        hy[o] = hash(static_cast<std::uint32_t>(cell[1] + o) ^ 0x9e3779b9u);
        hz[o] = hash(static_cast<std::uint32_t>(cell[2] + o) ^ 0x85ebca6bu);
    }
    for (auto lane = 0; lane < 3; ++lane) hs[lane] = hash(seeds[lane]);
    float value[3]{};
    Float3 gradient[3]{};
    for (auto corner = 0; corner < 8; ++corner)
    {
        const std::int32_t o[3] = {corner & 1, (corner >> 1) & 1, (corner >> 2) & 1};
        Float3 w{}, d{};
        for (auto k = 0; k < 3; ++k)
        {
            w[k] = o[k] != 0 ? t[k] : 1.0f - t[k];
            d[k] = o[k] != 0 ? dt[k] : -dt[k];
        }
        const auto weight = w[0] * w[1] * w[2];
        const auto shared = static_cast<std::uint32_t>(cell[0] + o[0]) ^ hy[o[1]] ^ hz[o[2]];
        for (auto lane = 0; lane < 3; ++lane)
        {
            // latticeGradient: hash(x ^ hash(y ^ ..) ^ hash(z ^ ..) ^ hash(seed)), XOR in the same grouping.
            const auto h = hash(shared ^ hs[lane]);
            const auto direction = h % 6u;
            const auto sign = (direction & 1u) == 0u ? 1.0f : -1.0f;
            const Float3 g = direction < 2u ? Float3{sign, 0, 0} : direction < 4u ? Float3{0, sign, 0} : Float3{0, 0, sign};
            const auto v = g[0] * (f[0] - static_cast<float>(o[0])) + g[1] * (f[1] - static_cast<float>(o[1])) +
                           g[2] * (f[2] - static_cast<float>(o[2]));
            value[lane] += weight * v;
            gradient[lane][0] += weight * g[0] + v * (d[0] * w[1] * w[2]);
            gradient[lane][1] += weight * g[1] + v * (w[0] * d[1] * w[2]);
            gradient[lane][2] += weight * g[2] + v * (w[0] * w[1] * d[2]);
        }
    }
    for (auto lane = 0; lane < 3; ++lane) out[lane] = {value[lane], gradient[lane][0], gradient[lane][1], gradient[lane][2]};
}

inline Float3 curl(const Float3 &p, std::uint32_t seed, std::int32_t octaves, float gain) noexcept
{
    if (!fractalDomain(p, octaves, gain)) return {0, 0, 0};
    // The three FBMs of the former fbmDerivative(p, hash(seed ^ ..), octaves, gain) calls, octave by octave in one walk.
    const std::uint32_t seeds[3] = {hash(seed ^ 0xa511e9b3u), hash(seed ^ 0x63d83595u), hash(seed ^ 0xb8d4c729u)};
    float value[3]{}, weight = 0.0f, amplitude = 1.0f, frequency = 1.0f;
    Float3 sums[3]{};
    for (auto octave = 0; octave < octaves; ++octave)
    {
        std::uint32_t octaveSeeds[3];
        for (auto lane = 0; lane < 3; ++lane) octaveSeeds[lane] = hash(seeds[lane] ^ static_cast<std::uint32_t>(octave));
        Float4 n[3];
        gradientDerivatives3({p[0] * frequency, p[1] * frequency, p[2] * frequency}, octaveSeeds, n);
        for (auto lane = 0; lane < 3; ++lane)
        {
            value[lane] += amplitude * n[lane][0];
            for (auto k = 0; k < 3; ++k) sums[lane][k] += amplitude * frequency * n[lane][1 + k];
        }
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0f;
    }
    Float4 derivative[3];
    for (auto lane = 0; lane < 3; ++lane)
        derivative[lane] = {value[lane] / weight, sums[lane][0] / weight, sums[lane][1] / weight, sums[lane][2] / weight};
    const auto &dx = derivative[0], &dy = derivative[1], &dz = derivative[2];
    auto frequencyWeight = 0.0f;
    amplitude = 1.0f;
    frequency = 1.0f;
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
