// Field kinds (docs/design/field-kinds.md): Composite, Procedural and Simulation Fields.
// The GPU twin is Runtime/Shared/Shaders/WorldField/WorldField.lsl; keep the two in step.
#include "LbWorldFieldKinds.h"
#include "liberafx/math/LbDeterministicMath.h"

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
        a.inside = std::max(a.inside, b.inside);
        a.count += b.count;
        a.distance = std::min(a.distance, b.distance);
        break;
    }
    case CompositeOp::Multiply:
    {
        const auto mask = b.influence;
        for (auto k = 0; k < 3; ++k)
        {
            a.force[k] *= mask;
            a.velocity[k] *= mask;
        }
        a.influence *= mask;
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
                      double nearest[3], double tangent[3], bool &hasTangent) noexcept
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
        direction[k] = d > 0 ? r[k] / d : 0.0;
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

namespace world_field_kinds_detail
{
struct Grid final
{
    std::array<std::int64_t, 3> dims{};
    std::array<double, 3> origin{};
    double cell = 1;
    std::size_t index(std::int64_t x, std::int64_t y, std::int64_t z) const noexcept
    {
        return static_cast<std::size_t>((z * dims[1] + y) * dims[0] + x);
    }
    // Trilinear lookup of xyz-per-cell values at a world position (cell centers at origin + (i + 0.5) * cell); 0 outside.
    void lookup(const std::vector<float> &values, const double p[3], double out[3]) const noexcept
    {
        out[0] = out[1] = out[2] = 0;
        double u[3];
        std::int64_t i0[3];
        for (auto k = 0; k < 3; ++k)
        {
            u[k] = std::clamp((p[k] - origin[k]) / cell - 0.5, 0.0, static_cast<double>(dims[k] - 1));
            i0[k] = std::min<std::int64_t>(static_cast<std::int64_t>(std::floor(u[k])), dims[k] - 1);
            u[k] -= static_cast<double>(i0[k]);
        }
        for (auto corner = 0; corner < 8; ++corner)
        {
            std::int64_t c[3];
            auto weight = 1.0;
            for (auto k = 0; k < 3; ++k)
            {
                const auto high = (corner >> k) & 1;
                c[k] = std::min<std::int64_t>(i0[k] + high, dims[k] - 1);
                weight *= high ? u[k] : 1.0 - u[k];
            }
            if (weight == 0) continue;
            const auto at = index(c[0], c[1], c[2]) * 3;
            for (auto k = 0; k < 3; ++k) out[k] += values[at + k] * weight;
        }
    }
};
} // namespace world_field_kinds_detail
using namespace world_field_kinds_detail;

void stepSimulation(const Definition &definition, Binding &binding, Memory *memory, const View &world, double time)
{
    if (definition.solver == Solver::Baked && definition.baked)
    {
        // A baked Field Sequence: the frame for this time (linear between frames) fills the same grid the live
        // solver fills, so CPU sampling and the GPU grid block are unchanged.
        const auto &baked = *definition.baked;
        const auto &header = baked.header;
        binding.lingerCell = header.boxSize[0] / header.dims[0];
        for (auto k = 0; k < 3; ++k)
        {
            binding.lingerDims[k] = header.dims[k];
            binding.lingerOrigin[k] = binding.origin[k] + header.boxMin[k];
        }
        std::uint32_t first = 0, second = 0;
        auto blend = 0.0;
        bake::frameAt(header, time, first, second, blend);
        const auto cells = static_cast<std::size_t>(header.cellsPerFrame());
        const auto *a = baked.frame(first);
        const auto *b = baked.frame(second);
        binding.linger.resize(cells * 3);
        for (std::size_t cell = 0; cell < cells; ++cell)
            for (auto k = 0; k < 3; ++k)
            {
                const auto at = cell * header.channels + static_cast<std::size_t>(k);
                binding.linger[cell * 3 + static_cast<std::size_t>(k)] =
                    static_cast<float>(a[at] + (static_cast<double>(b[at]) - a[at]) * blend);
            }
        return;
    }
    auto grid = Grid{};
    grid.cell = definition.cell;
    for (auto k = 0; k < 3; ++k)
    {
        grid.dims[k] = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::ceil(2 * definition.extent[k] / definition.cell)), 1, 64);
        grid.origin[k] = binding.origin[k] - 0.5 * definition.cell * static_cast<double>(grid.dims[k]);
    }
    const auto cells = static_cast<std::size_t>(grid.dims[0] * grid.dims[1] * grid.dims[2]);
    binding.lingerOrigin = grid.origin;
    binding.lingerCell = grid.cell;
    binding.lingerDims = grid.dims;
    if (!memory)
    {
        binding.linger.assign(cells * 3, 0.0f);
        return;
    }
    auto &v = memory->velocity;
    if (memory->velocityDims != grid.dims || v.size() != cells * 3 || time < memory->velocityTime)
    {
        v.assign(cells * 3, 0.0f);
        memory->velocityDims = grid.dims;
        memory->velocityTime = time;
    }
    // One step a bind; a long gap (a hitch, a seek forward) takes at most a tenth of a second.
    const auto dt = std::min(time - memory->velocityTime, 0.1);
    memory->velocityTime = time;
    if (dt > 0)
    {
        auto center = [&](std::int64_t x, std::int64_t y, std::int64_t z, double out[3]) {
            const std::int64_t i[3] = {x, y, z};
            for (auto k = 0; k < 3; ++k) out[k] = grid.origin[k] + (static_cast<double>(i[k]) + 0.5) * grid.cell;
        };
        // 1. The source Field's force accelerates each cell.
        if (definition.source != kLbNoField)
            for (std::int64_t z = 0; z < grid.dims[2]; ++z)
                for (std::int64_t y = 0; y < grid.dims[1]; ++y)
                    for (std::int64_t x = 0; x < grid.dims[0]; ++x)
                    {
                        double c[3];
                        center(x, y, z, c);
                        const auto s = sample(world, definition.source, c);
                        const auto at = grid.index(x, y, z) * 3;
                        for (auto k = 0; k < 3; ++k) v[at + k] += static_cast<float>(s.force[k] * dt);
                    }
        // 2. Semi-Lagrangian advection: each cell takes the velocity from where it came from.
        auto moved = std::vector<float>(v.size());
        for (std::int64_t z = 0; z < grid.dims[2]; ++z)
            for (std::int64_t y = 0; y < grid.dims[1]; ++y)
                for (std::int64_t x = 0; x < grid.dims[0]; ++x)
                {
                    const auto at = grid.index(x, y, z) * 3;
                    double c[3], from[3], value[3];
                    center(x, y, z, c);
                    for (auto k = 0; k < 3; ++k) from[k] = c[k] - v[at + k] * dt;
                    grid.lookup(v, from, value);
                    for (auto k = 0; k < 3; ++k) moved[at + k] = static_cast<float>(value[k]);
                }
        // 3. Diffusion: a share of each cell moves toward the mean of its neighbours (walls read as still air).
        const auto spread = std::clamp(definition.diffusion, 0.0, 1.0);
        auto neighbour = [&](const std::vector<float> &values, std::int64_t x, std::int64_t y, std::int64_t z, int k) -> double {
            if (x < 0 || y < 0 || z < 0 || x >= grid.dims[0] || y >= grid.dims[1] || z >= grid.dims[2]) return 0.0;
            return values[grid.index(x, y, z) * 3 + static_cast<std::size_t>(k)];
        };
        for (std::int64_t z = 0; z < grid.dims[2]; ++z)
            for (std::int64_t y = 0; y < grid.dims[1]; ++y)
                for (std::int64_t x = 0; x < grid.dims[0]; ++x)
                {
                    const auto at = grid.index(x, y, z) * 3;
                    for (auto k = 0; k < 3; ++k)
                    {
                        const auto mean = (neighbour(moved, x - 1, y, z, k) + neighbour(moved, x + 1, y, z, k) +
                                           neighbour(moved, x, y - 1, z, k) + neighbour(moved, x, y + 1, z, k) +
                                           neighbour(moved, x, y, z - 1, k) + neighbour(moved, x, y, z + 1, k)) / 6.0;
                        v[at + k] = static_cast<float>(moved[at + k] + (mean - moved[at + k]) * spread);
                    }
                }
        // 4. Fluid: remove the divergence (Jacobi pressure solve), so the wind swirls around instead of piling up.
        if (definition.solver == Solver::Fluid)
        {
            auto divergence = std::vector<double>(cells), pressure = std::vector<double>(cells), next = std::vector<double>(cells);
            for (std::int64_t z = 0; z < grid.dims[2]; ++z)
                for (std::int64_t y = 0; y < grid.dims[1]; ++y)
                    for (std::int64_t x = 0; x < grid.dims[0]; ++x)
                        divergence[grid.index(x, y, z)] =
                            0.5 * (neighbour(v, x + 1, y, z, 0) - neighbour(v, x - 1, y, z, 0) + neighbour(v, x, y + 1, z, 1) -
                                   neighbour(v, x, y - 1, z, 1) + neighbour(v, x, y, z + 1, 2) - neighbour(v, x, y, z - 1, 2));
            auto at = [&](const std::vector<double> &values, std::int64_t x, std::int64_t y, std::int64_t z) -> double {
                x = std::clamp<std::int64_t>(x, 0, grid.dims[0] - 1);
                y = std::clamp<std::int64_t>(y, 0, grid.dims[1] - 1);
                z = std::clamp<std::int64_t>(z, 0, grid.dims[2] - 1);
                return values[grid.index(x, y, z)];
            };
            for (auto iteration = 0; iteration < 20; ++iteration)
            {
                for (std::int64_t z = 0; z < grid.dims[2]; ++z)
                    for (std::int64_t y = 0; y < grid.dims[1]; ++y)
                        for (std::int64_t x = 0; x < grid.dims[0]; ++x)
                            next[grid.index(x, y, z)] = (at(pressure, x - 1, y, z) + at(pressure, x + 1, y, z) + at(pressure, x, y - 1, z) +
                                                         at(pressure, x, y + 1, z) + at(pressure, x, y, z - 1) + at(pressure, x, y, z + 1) -
                                                         divergence[grid.index(x, y, z)]) / 6.0;
                pressure.swap(next);
            }
            for (std::int64_t z = 0; z < grid.dims[2]; ++z)
                for (std::int64_t y = 0; y < grid.dims[1]; ++y)
                    for (std::int64_t x = 0; x < grid.dims[0]; ++x)
                    {
                        const auto i = grid.index(x, y, z) * 3;
                        v[i + 0] -= static_cast<float>(0.5 * (at(pressure, x + 1, y, z) - at(pressure, x - 1, y, z)));
                        v[i + 1] -= static_cast<float>(0.5 * (at(pressure, x, y + 1, z) - at(pressure, x, y - 1, z)));
                        v[i + 2] -= static_cast<float>(0.5 * (at(pressure, x, y, z + 1) - at(pressure, x, y, z - 1)));
                    }
        }
        // 5. Decay.
        if (definition.decay > 0)
        {
            const auto keep = static_cast<float>(liberafx::math::deterministic::exp(-dt / definition.decay));
            for (auto &value : v) value *= keep;
        }
        for (auto &value : v)
            if (!std::isfinite(value)) value = 0;
    }
    binding.linger = v;
}
} // namespace liberafx::world_field::detail
