// Field kinds (docs/design/field-kinds.md): Composite and Procedural Fields, and reading a Simulation Field
// (its step is LbWorldFieldSimulation.cpp).
// The GPU twin is Core/Shared/Shaders/WorldField/WorldField.lsl; keep the two in step.
#include "LbWorldFieldKinds.h"
#include "../Math/LbDeterministicMath.h"

#include "LbFieldNoise.h"

#include <algorithm>
#include <cmath>

namespace liberafx::world_field::detail
{
namespace world_field_kinds_detail
{
void lerp3(double out[3], const double a[3], const double b[3], double t) noexcept
{
    for (auto k = 0; k < 3; ++k) out[k] = a[k] + (b[k] - a[k]) * t;
}

// The values a Composite takes from one side as a whole (they do not add up).
void takeNearest(Sample &into, const Sample &from) noexcept
{
    for (auto k = 0; k < 3; ++k)
    {
        into.direction[k] = from.direction[k];
        into.nearest[k] = from.nearest[k];
        into.tangent[k] = from.tangent[k];
    }
    into.along = from.along;
    into.captured = from.captured;
    into.sinceCaptured = from.sinceCaptured;
    into.captureOrder = from.captureOrder;
    for (auto k = 0; k < 4; ++k) into.color[k] = from.color[k];
}
} // namespace world_field_kinds_detail
using namespace world_field_kinds_detail;

void combine(Sample &a, const Sample &b, CompositeOp op, double t) noexcept
{
    const auto overBudget = a.overBudget || b.overBudget;
    switch (op)
    {
    case CompositeOp::Add:
    {
        const auto bNearer = b.distance < a.distance;
        if (bNearer) takeNearest(a, b);
        for (auto k = 0; k < 3; ++k)
        {
            a.force[k] += b.force[k];
            a.velocity[k] += b.velocity[k];
        }
        a.influence = std::max(a.influence, b.influence);
        a.density = std::max(a.density, b.density);
        a.temperature += b.temperature;
        a.inside = std::max(a.inside, b.inside);
        a.count += b.count;
        a.distance = std::min(a.distance, b.distance);
        break;
    }
    case CompositeOp::Multiply:
    {
        const auto mask = t;
        for (auto k = 0; k < 3; ++k)
        {
            a.force[k] *= mask;
            a.velocity[k] *= mask;
        }
        a.influence *= mask;
        a.density *= mask;
        a.temperature *= mask;
        a.inside = std::min(a.inside, b.inside);
        break;
    }
    case CompositeOp::Blend:
    {
        t = std::clamp(t, 0.0, 1.0);
        const auto mixed = Sample{a};
        if (t >= 0.5) takeNearest(a, b);
        lerp3(a.force, mixed.force, b.force, t);
        lerp3(a.velocity, mixed.velocity, b.velocity, t);
        a.influence = mixed.influence + (b.influence - mixed.influence) * t;
        a.density = mixed.density + (b.density - mixed.density) * t;
        a.temperature = mixed.temperature + (b.temperature - mixed.temperature) * t;
        a.inside = mixed.inside + (b.inside - mixed.inside) * t;
        a.count = mixed.count + (b.count - mixed.count) * t;
        a.distance = mixed.distance + (b.distance - mixed.distance) * t;
        a.along = mixed.along + (b.along - mixed.along) * t;
        for (auto k = 0; k < 4; ++k) a.color[k] = mixed.color[k] + (b.color[k] - mixed.color[k]) * t;
        break;
    }
    case CompositeOp::Max:
        if (b.influence > a.influence) a = b;
        break;
    case CompositeOp::Min:
        if (b.influence < a.influence) a = b;
        break;
    case CompositeOp::Carry: // no fold: sample() moves the place
        break;
    }
    a.overBudget = overBudget;
}

void bindProcedural(const Definition &definition, const Matrix &world, Binding &binding) noexcept
{
    double offset[3] = {definition.offset[0], definition.offset[1], definition.offset[2]}, center[3];
    transformPoint(world, offset, center);
    double end[3] = {definition.end[0], definition.end[1], definition.end[2]}, worldEnd[3];
    transformVector(world, end, worldEnd);
    for (auto k = 0; k < 3; ++k)
    {
        binding.origin[k] = center[k];
        binding.end[k] = worldEnd[k];
    }
    binding.pattern = definition.pattern;
    binding.frequency = definition.frequency;
    binding.octaves = definition.octaves;
    binding.speed = definition.speed;
    binding.seed = definition.seed;
    binding.falloff = definition.falloff;
}

void sampleProcedural(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double nearest[3], double tangent[3], bool &hasTangent, std::uint32_t needs,
                      const AnewReading *anew, double centre) noexcept
{
    const auto strength = binding.strength;
    double r[3] = {p[0] - binding.origin[0], p[1] - binding.origin[1], p[2] - binding.origin[2]};
    if (binding.pattern == Pattern::Noise)
    {
        // The noise domain flows along the diagonal at speed, so the pattern drifts through the effect.
        const auto drift = static_cast<float>(binding.speed * binding.time);
        const auto f = static_cast<float>(binding.frequency);
        noise::Float3 q{static_cast<float>(r[0]) * f + drift, static_cast<float>(r[1]) * f + drift,
                        static_cast<float>(r[2]) * f + drift};
        auto gain = 1.0;
        if (anew)
        {
            const auto t = std::min(anew->reach * std::abs(binding.frequency), 1.0);
            const auto apart = t * t * (3 - 2 * t);
            for (auto k = 0; k < 3; ++k) q[k] += static_cast<float>(anew->cells[k] * apart);
            gain += (anew->gain - 1) * apart;
        }
        const auto octaves = static_cast<std::int32_t>(binding.octaves);
        // One lattice walk gives both, and only what the reader uses is computed (#292).
        const auto scalarSeed = noise::hash(binding.seed ^ 0x5bd1e995u);
        noise::Float3 curl{};
        auto scalar = 0.0f;
        if ((needs & (NeedForce | NeedDirection)) != 0)
            curl = noise::curl(q, binding.seed, octaves, 0.5f, scalarSeed, (needs & NeedInfluence) != 0 ? &scalar : nullptr);
        else if ((needs & NeedInfluence) != 0) scalar = noise::fbm(q, scalarSeed, octaves, 0.5f);
        // Curl noise has an RMS magnitude near 0.5, so Strength is about twice the typical push.
        for (auto k = 0; k < 3; ++k) force[k] = static_cast<double>(curl[k]) * strength * gain;
        const auto length = std::sqrt(force[0] * force[0] + force[1] * force[1] + force[2] * force[2]);
        for (auto k = 0; k < 3; ++k) direction[k] = length > 0 ? force[k] / length : 0.0;
        result.influence = (static_cast<double>(scalar) * gain + 1.0) * 0.5;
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

void sampleSimulation(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double velocity[3]) noexcept
{
    lingerLookup(binding, p, velocity);
    auto inside = !binding.linger.empty();
    for (auto k = 0; k < 3 && inside; ++k)
    {
        const auto low = binding.lingerOrigin[k];
        inside = p[k] >= low && p[k] <= low + binding.lingerCell * static_cast<double>(binding.lingerDims[k]);
    }
    const auto speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    for (auto k = 0; k < 3; ++k)
    {
        force[k] = velocity[k] * binding.strength;
        direction[k] = speed > 0 ? velocity[k] / speed : 0.0;
    }
    result.inside = inside ? 1 : 0;
    result.count = result.inside;
    result.distance = inside ? 0 : binding.radius;
    result.influence = std::min(1.0, speed);
}
} // namespace liberafx::world_field::detail
