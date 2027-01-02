#pragma once
// #292: the World Field and noise bodies as they were before they were sped up (batch 10), kept as the reference the
// bit tests compare with. Do not optimize or fix this file: a change of the formulas is made in Core and in
// WorldField.lsl, and then here.
#include "../../Source/Fields/LbFieldNoise.h"
#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldFluids.h"
#include "../../Source/Fields/LbWorldFieldInternal.h"
#include "../../Source/Fields/LbWorldFieldKinds.h"
#include "../../Source/Fields/LbWorldFieldSdf.h"
#include "../../Source/Math/LbDeterministicMath.h"
#include "../../Source/Math/LbFloatPolicy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace liberafx::world_field_reference
{
namespace noise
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

// Weighted absolute gradient noise, 0..1 (GradientNoise.lsl LiberaGpuTurbulence).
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
    // RMS near 0.5 for every octave count and gain (see GradientNoise.lsl LiberaGpuCurlNoise).
    const auto scale = 0.4f * weight / std::sqrt(frequencyWeight);
    // dx.yzw = gradient: [1]=x, [2]=y, [3]=z.
    return {(dz[2] - dy[3]) * scale, (dx[3] - dz[1]) * scale, (dy[1] - dx[2]) * scale};
}
} // namespace noise

using namespace world_field;

inline void sampleProcedural(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double nearest[3], double tangent[3], bool &hasTangent, double centre) noexcept
{
    const auto strength = binding.strength;
    double r[3] = {p[0] - binding.origin[0], p[1] - binding.origin[1], p[2] - binding.origin[2]};
    if (binding.pattern == Pattern::Noise)
    {
        // The noise domain flows along the diagonal at speed, so the pattern drifts through the effect.
        const auto drift = static_cast<float>(binding.speed * binding.time);
        const auto f = static_cast<float>(binding.frequency);
        const noise::Float3 q{static_cast<float>(r[0]) * f + drift, static_cast<float>(r[1]) * f + drift,
                              static_cast<float>(r[2]) * f + drift};
        const auto octaves = static_cast<std::int32_t>(binding.octaves);
        const auto curl = noise::curl(q, binding.seed, octaves, 0.5f);
        const auto scalar = noise::fbm(q, noise::hash(binding.seed ^ 0x5bd1e995u), octaves, 0.5f);
        // Curl noise has an RMS magnitude near 0.5, so Strength is about twice the typical push.
        for (auto k = 0; k < 3; ++k) force[k] = static_cast<double>(curl[k]) * strength;
        const auto length = std::sqrt(force[0] * force[0] + force[1] * force[1] + force[2] * force[2]);
        for (auto k = 0; k < 3; ++k) direction[k] = length > 0 ? force[k] / length : 0.0;
        result.influence = (static_cast<double>(scalar) + 1.0) * 0.5;
        result.inside = 1;
        result.count = 1;
        result.distance = 0;
        return;
    }
    if (binding.pattern == Pattern::Gradient)
    {
        const auto *ab = binding.end.data();
        const auto squared = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        const auto raw = squared > 0 ? (r[0] * ab[0] + r[1] * ab[1] + r[2] * ab[2]) / squared : 0.0;
        const auto t = std::clamp(raw, 0.0, 1.0);
        const auto length = std::sqrt(squared);
        double gap[3];
        for (auto k = 0; k < 3; ++k)
        {
            nearest[k] = binding.origin[k] + ab[k] * t;
            direction[k] = length > 0 ? ab[k] / length : 0.0;
            tangent[k] = direction[k];
            force[k] = direction[k] * strength * t;
            gap[k] = p[k] - nearest[k];
        }
        hasTangent = length > 0;
        result.influence = t;
        result.along = t;
        result.inside = raw >= 0 && raw <= 1 ? 1 : 0;
        result.count = 1;
        result.distance = std::sqrt(gap[0] * gap[0] + gap[1] * gap[1] + gap[2] * gap[2]);
        return;
    }
    // Radial: outward from the origin, fading to 0 at radius by the falloff power.
    const auto d = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    const auto radius = binding.radius;
    const auto weight = d < radius ? liberafx::math::deterministic::pow(1.0 - d / radius, binding.falloff) : 0.0;
    for (auto k = 0; k < 3; ++k)
    {
        direction[k] = d > centre ? r[k] / d : 0.0;
        force[k] = direction[k] * strength * weight;
        nearest[k] = binding.origin[k];
    }
    result.influence = weight;
    result.inside = d <= radius ? 1 : 0;
    result.count = result.inside;
    result.distance = d;
}

inline double length3(const double v[3]) noexcept { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// v rotated by the inverse of the unit quaternion q (field -> shape local).
inline void rotateInverse(const std::array<double, 4> &q, const double v[3], double out[3]) noexcept
{
    const double x = -q[0], y = -q[1], z = -q[2], w = q[3];
    const double t[3] = {2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])};
    out[0] = v[0] + w * t[0] + (y * t[2] - z * t[1]);
    out[1] = v[1] + w * t[1] + (z * t[0] - x * t[2]);
    out[2] = v[2] + w * t[2] + (x * t[1] - y * t[0]);
}

inline double gridDistance(const bake::Data &grid, const double q[3]) noexcept;

inline double primitive(const SdfShape &shape, const double p[3]) noexcept
{
    switch (shape.primitive)
    {
    case SdfPrimitive::Sphere: return length3(p) - shape.size[0];
    case SdfPrimitive::Box:
    {
        double q[3], outside[3];
        for (auto k = 0; k < 3; ++k)
        {
            q[k] = std::abs(p[k]) - shape.size[static_cast<std::size_t>(k)];
            outside[k] = std::max(q[k], 0.0);
        }
        return length3(outside) + std::min(std::max(q[0], std::max(q[1], q[2])), 0.0);
    }
    case SdfPrimitive::Capsule:
    {
        const double q[3] = {p[0], p[1] - std::clamp(p[1], -shape.size[1], shape.size[1]), p[2]};
        return length3(q) - shape.size[0];
    }
    case SdfPrimitive::Torus:
    {
        const auto ring = std::sqrt(p[0] * p[0] + p[2] * p[2]) - shape.size[0];
        return std::sqrt(ring * ring + p[1] * p[1]) - shape.size[1];
    }
    case SdfPrimitive::Plane: return p[1];
    case SdfPrimitive::Grid: return shape.grid ? gridDistance(*shape.grid, p) : 1e30;
    }
    return 0;
}

inline double fold(SdfOp op, double a, double b, double k) noexcept
{
    const auto smooth = k > 0;
    switch (op)
    {
    case SdfOp::Union: return std::min(a, b);
    case SdfOp::Subtract: return std::max(a, -b);
    case SdfOp::Intersect: return std::max(a, b);
    case SdfOp::SmoothUnion:
    {
        if (!smooth) return std::min(a, b);
        const auto h = std::clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
        return b + (a - b) * h - k * h * (1 - h);
    }
    case SdfOp::SmoothSubtract:
    {
        if (!smooth) return std::max(a, -b);
        const auto h = std::clamp(0.5 - 0.5 * (b + a) / k, 0.0, 1.0);
        return a + (-b - a) * h + k * h * (1 - h);
    }
    case SdfOp::SmoothIntersect:
    {
        if (!smooth) return std::max(a, b);
        const auto h = std::clamp(0.5 - 0.5 * (b - a) / k, 0.0, 1.0);
        return b + (a - b) * h + k * h * (1 - h);
    }
    }
    return a;
}

inline double gridValue(const bake::Data &grid, std::int64_t x, std::int64_t y, std::int64_t z) noexcept
{
    const auto &dims = grid.header.dims;
    return grid.values[static_cast<std::size_t>((z * dims[1] + y) * dims[0] + x)];
}

// Trilinear on cell centres; beyond the outer centres, the value there plus the distance to it.
inline double gridDistance(const bake::Data &grid, const double q[3]) noexcept
{
    const auto &h = grid.header;
    const auto cell = h.boxSize[0] / h.dims[0];
    double clamped[3], gap[3], u[3];
    std::int64_t i0[3];
    for (auto k = 0; k < 3; ++k)
    {
        // Clamped to the outer cell centres, so the value plus the gap stays exact for a true distance grid.
        const auto low = h.boxMin[static_cast<std::size_t>(k)], high = low + h.boxSize[static_cast<std::size_t>(k)];
        clamped[k] = std::clamp(q[k], low + 0.5 * cell, high - 0.5 * cell);
        gap[k] = q[k] - clamped[k];
        const auto last = static_cast<double>(h.dims[static_cast<std::size_t>(k)] - 1);
        u[k] = std::clamp((clamped[k] - low) / cell - 0.5, 0.0, last);
        i0[k] = std::min(static_cast<std::int64_t>(std::floor(u[k])), static_cast<std::int64_t>(last));
        u[k] -= static_cast<double>(i0[k]);
    }
    auto value = 0.0;
    for (auto corner = 0; corner < 8; ++corner)
    {
        std::int64_t c[3];
        auto weight = 1.0;
        for (auto k = 0; k < 3; ++k)
        {
            const auto high = (corner >> k) & 1;
            c[k] = std::min<std::int64_t>(i0[k] + high, h.dims[static_cast<std::size_t>(k)] - 1);
            weight *= high ? u[k] : 1 - u[k];
        }
        if (weight != 0) value += gridValue(grid, c[0], c[1], c[2]) * weight;
    }
    return value + length3(gap);
}
inline double sdfShapesDistance(const std::vector<SdfShape> &shapes, const double q[3]) noexcept
{
    auto distance = 1e30;
    for (std::size_t index = 0; index < shapes.size(); ++index)
    {
        const auto &shape = shapes[index];
        const double offset[3] = {q[0] - shape.center[0], q[1] - shape.center[1], q[2] - shape.center[2]};
        double local[3];
        rotateInverse(shape.rotation, offset, local);
        const auto d = primitive(shape, local);
        distance = index == 0 ? d : fold(shape.op, distance, d, shape.smooth);
    }
    return distance;
}

inline double sdfLocalDistance(const Binding &binding, const double q[3]) noexcept
{
    return sdfShapesDistance(binding.sdfShapes, q);
}

inline void sampleSdf(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
               double nearest[3]) noexcept
{
    const auto &m = binding.sdfWorldToLocal;
    const double q[3] = {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
                         m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
    const auto local = sdfLocalDistance(binding, q);
    auto step = 1e-3, cell = 1e30;
    for (const auto &shape : binding.sdfShapes)
        if (shape.grid) cell = std::min(cell, shape.grid->header.boxSize[0] / shape.grid->header.dims[0]), step = 0.5 * cell;
    double gradient[3];
    for (auto k = 0; k < 3; ++k)
    {
        double a[3] = {q[0], q[1], q[2]}, b[3] = {q[0], q[1], q[2]};
        a[k] += step;
        b[k] -= step;
        gradient[k] = sdfLocalDistance(binding, a) - sdfLocalDistance(binding, b);
    }
    // To world by the transpose of the world-to-local rows.
    double normal[3];
    for (auto k = 0; k < 3; ++k) normal[k] = m[static_cast<std::size_t>(k)] * gradient[0] + m[static_cast<std::size_t>(4 + k)] * gradient[1] + m[static_cast<std::size_t>(8 + k)] * gradient[2];
    const auto length = length3(normal);
    if (length > 1e-12)
        for (auto k = 0; k < 3; ++k) normal[k] /= length;
    else
        normal[0] = 0, normal[1] = 1, normal[2] = 0;
    const auto distance = local * binding.sdfScale;
    const auto influence = distance <= 0 ? 1.0 : std::max(0.0, 1.0 - distance / binding.radius);
    result.distance = distance;
    result.inside = distance <= 0 ? 1 : 0;
    result.influence = influence;
    result.count = influence > 0 ? 1 : 0;
    for (auto k = 0; k < 3; ++k)
    {
        direction[k] = normal[k];
        nearest[k] = p[k] - normal[k] * distance;
    }
    double push[3]{};
    switch (binding.sdfForce)
    {
    case SdfForce::Repel:
        for (auto k = 0; k < 3; ++k) push[k] = normal[k];
        break;
    case SdfForce::Attract:
    {
        const auto pull = std::clamp((distance - binding.hover) / binding.radius, -1.0, 1.0);
        for (auto k = 0; k < 3; ++k) push[k] = -normal[k] * pull;
        break;
    }
    case SdfForce::Flow:
    {
        const auto &d = binding.sdfDirection;
        const auto along = d[0] * normal[0] + d[1] * normal[1] + d[2] * normal[2];
        double tangent[3];
        for (auto k = 0; k < 3; ++k) tangent[k] = d[static_cast<std::size_t>(k)] - normal[k] * along;
        const auto size = length3(tangent);
        if (size > 1e-9)
            for (auto k = 0; k < 3; ++k) push[k] = tangent[k] / size;
        break;
    }
    case SdfForce::None: break;
    }
    for (auto k = 0; k < 3; ++k) force[k] += push[k] * binding.strength * influence;
}

inline Sample sample(const View &view, std::size_t definition, const double effectPosition[3]) noexcept
{
    const auto normalize = [](double v[3]) {
        const auto length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (length > 0)
            for (auto axis = 0; axis < 3; ++axis) v[axis] /= length;
    };
    auto result = Sample{};
    if (!view.bindings || definition >= view.bindings->size()) return result;
    const auto &binding = (*view.bindings)[definition];
    if (binding.kind == Kind::Composite)
    {
        // The compiler never puts a Composite in first, b or weight, so this goes one level deep.
        auto isLeaf = [&](std::uint32_t index) {
            return index < view.bindings->size() && index != definition && (*view.bindings)[index].kind != Kind::Composite;
        };
        if (!isLeaf(binding.first)) return result;
        result = world_field_reference::sample(view, binding.first, effectPosition);
        for (const auto &step : binding.steps)
        {
            if (!isLeaf(step.b)) continue;
            const auto t = isLeaf(step.weight) ? world_field_reference::sample(view, step.weight, effectPosition).influence : step.blend;
            const auto b = world_field_reference::sample(view, step.b, effectPosition);
            detail::combine(result, b, step.op, step.op == CompositeOp::Multiply ? b.influence : t);
        }
        return result;
    }
    double p[3];
    transformPoint(view.world, effectPosition, p);
    const auto centre = detail::centreSize(effectPosition);
    double worldDirection[3]{}, worldForce[3]{}, worldNearest[3]{p[0], p[1], p[2]}, lineTangent[3]{};
    result.distance = binding.radius;
    if (binding.kind == Kind::CollectParticles && binding.shape == Shape::Ribbon)
    {
        auto settings = field::ProximitySettings{};
        settings.radius = binding.radius;
        auto proximity = field::ProximityResult{};
        // Bounded work per particle: a dense ribbon fails loudly instead of stalling the frame.
        constexpr std::size_t kSegmentBudget = 4096;
        const auto queried = binding.polyline.query(p, settings, kSegmentBudget, proximity);
        if (queried != Result::Ok) result.overBudget = true;
        else if (proximity.inside)
        {
            result.inside = 1;
            result.count = 1;
            result.influence = proximity.influence;
            result.distance = proximity.distance;
            result.along = proximity.parameter;
            for (auto axis = 0; axis < 3 && proximity.distance > centre; ++axis)
            {
                worldDirection[axis] = proximity.direction[axis];
                worldNearest[axis] = p[axis] + proximity.direction[axis] * proximity.distance;
            }
            double tangent[3] = {proximity.tangent[0], proximity.tangent[1], proximity.tangent[2]};
            std::copy_n(tangent, 3, lineTangent);
            transformVector(view.inverse, tangent, result.tangent);
            normalize(result.tangent);
            if (!binding.lineVelocities.empty()) // #350
            {
                const auto *ends = &binding.lineVelocities[std::size_t{proximity.segment} * 8];
                double velocity[3];
                for (auto axis = 0; axis < 3; ++axis)
                {
                    velocity[axis] = ends[axis] + (static_cast<double>(ends[4 + axis]) - ends[axis]) * proximity.segmentT;
                    worldForce[axis] = velocity[axis] * binding.strength;
                }
                transformVector(view.inverse, velocity, result.velocity);
            }
        }
    }
    else if (binding.kind == Kind::CollectParticles && !binding.cellItems.empty())
    {
        auto best = binding.radius * binding.radius;
        auto found = false;
        auto nearestIndex = std::uint32_t{};
        std::int64_t from[3]{}, to[3]{};
        auto overlaps = true;
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto lowCell = std::floor((p[axis] - binding.radius - binding.origin[axis]) / binding.cell);
            const auto highCell = std::floor((p[axis] + binding.radius - binding.origin[axis]) / binding.cell);
            if (!std::isfinite(lowCell) || !std::isfinite(highCell) || highCell < 0 ||
                lowCell > static_cast<double>(binding.dims[axis] - 1))
            {
                overlaps = false;
                break;
            }
            from[axis] = std::max<std::int64_t>(0, static_cast<std::int64_t>(lowCell));
            to[axis] = std::min<std::int64_t>(binding.dims[axis] - 1, static_cast<std::int64_t>(highCell));
        }
        if (!overlaps) to[0] = from[0] - 1;
        for (auto z = from[2]; z <= to[2]; ++z)
            for (auto y = from[1]; y <= to[1]; ++y)
                for (auto x = from[0]; x <= to[0]; ++x)
                {
                    const auto c = static_cast<std::size_t>((z * binding.dims[1] + y) * binding.dims[0] + x);
                    for (auto i = binding.cellStart[c]; i < binding.cellStart[c + 1]; ++i)
                    {
                        const auto *q = &binding.points[static_cast<std::size_t>(binding.cellItems[i]) * 3];
                        const double d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
                        const auto squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                        if (squared > binding.radius * binding.radius) continue;
                        result.count += 1;
                        if (squared <= best)
                        {
                            best = squared;
                            found = true;
                            nearestIndex = binding.cellItems[i];
                            worldNearest[0] = q[0];
                            worldNearest[1] = q[1];
                            worldNearest[2] = q[2];
                        }
                    }
                }
        if (found)
        {
            const auto distance = std::sqrt(best);
            result.inside = 1;
            result.distance = distance;
            result.influence = std::clamp(1.0 - distance / binding.radius, 0.0, 1.0);
            if (nearestIndex < binding.colors.size()) unpackColor(binding.colors[nearestIndex], result.color);
            if (nearestIndex < binding.captureRank.size() && binding.captureRank[nearestIndex] != kLbNotCaptured)
            {
                result.captured = 1;
                result.captureOrder = binding.captureRank[nearestIndex];
                result.sinceCaptured = binding.time - binding.capturedAt[nearestIndex];
            }
            if (distance > centre)
                for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / distance;
        }
    }
    else if (binding.kind == Kind::CollectFields || binding.kind == Kind::PublishAttractor)
    {
        detail::sampleAttractors(binding.attractors, binding.combine, p, result, worldDirection, worldForce, worldNearest, centre);
        detail::lingerLookup(binding, p, worldForce);
    }
    else if (binding.kind == Kind::Procedural)
    {
        double worldTangent[3]{};
        auto hasTangent = false;
        sampleProcedural(binding, p, result, worldDirection, worldForce, worldNearest, worldTangent, hasTangent, centre);
        if (hasTangent)
        {
            transformVector(view.inverse, worldTangent, result.tangent);
            normalize(result.tangent);
        }
    }
    else if (binding.kind == Kind::Simulation)
    {
        double worldVelocity[3]{};
        detail::sampleSimulation(binding, p, result, worldDirection, worldForce, worldVelocity);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    else if (binding.kind == Kind::Sdf) sampleSdf(binding, p, result, worldDirection, worldForce, worldNearest);
    else if (binding.kind == Kind::CollectFluids || binding.kind == Kind::Gather)
    {
        double worldVelocity[3]{};
        detail::sampleFluids(binding, p, result, worldDirection, worldForce, worldVelocity);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    else if (binding.kind == Kind::CollectExternal)
    {
        double worldVelocity[3]{};
        detail::sampleExternals(binding, p, result, worldDirection, worldForce, worldNearest, worldVelocity, centre);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    if (binding.pulls)
    {
        normalize(lineTangent);
        const double around[3] = {lineTangent[1] * worldDirection[2] - lineTangent[2] * worldDirection[1],
            lineTangent[2] * worldDirection[0] - lineTangent[0] * worldDirection[2],
            lineTangent[0] * worldDirection[1] - lineTangent[1] * worldDirection[0]};
        for (auto axis = 0; axis < 3; ++axis)
            worldForce[axis] = (worldDirection[axis] * binding.strength + lineTangent[axis] * binding.flow + around[axis] * binding.swirl) *
                result.influence;
    }
    transformVector(view.inverse, worldDirection, result.direction);
    normalize(result.direction);
    transformVector(view.inverse, worldForce, result.force);
    transformPoint(view.inverse, worldNearest, result.nearest);
    return result;
}
} // namespace liberafx::world_field_reference
