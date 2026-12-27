#include "LbWorldFieldFluids.h"

#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// Fluid Field (docs/design/field-kinds.md §7.1): Collect Libera Fluids reads the coarse velocity and
// density grids that engines reduce from tagged Fluid 2D / 3D simulations and read back asynchronously.
namespace liberafx::world_field::detail
{
namespace world_field_fluids_detail
{
// A point on the face of a fluid counts as inside, also when a turn rounds it out: this part of a cell (WorldField.lsl).
constexpr auto kLbFluidFaceCells = .01;

std::uint32_t floatBits(double value) noexcept
{
    const auto f = static_cast<float>(value);
    auto word = std::uint32_t{};
    std::memcpy(&word, &f, sizeof word);
    return word;
}

Matrix multiply(const Matrix &a, const Matrix &b) noexcept
{
    auto out = Matrix{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
        {
            auto sum = 0.0;
            for (auto k = 0; k < 4; ++k) sum += a[row * 4 + k] * b[k * 4 + column];
            out[row * 4 + column] = sum;
        }
    return out;
}

// Trilinear lookup of one fluid at grid coordinates g (cell centers at i + 0.5): velocity, density and temperature.
void lookup(const Fluid &fluid, const double g[3], double velocity[3], double &density, double &temperature) noexcept
{
    double u[3];
    std::int64_t i0[3];
    for (auto k = 0; k < 3; ++k)
    {
        u[k] = std::clamp(g[k] - 0.5, 0.0, static_cast<double>(fluid.dims[k] - 1));
        i0[k] = std::min<std::int64_t>(static_cast<std::int64_t>(std::floor(u[k])), fluid.dims[k] - 1);
        u[k] -= static_cast<double>(i0[k]);
    }
    velocity[0] = velocity[1] = velocity[2] = 0;
    density = temperature = 0;
    if (fluid.cells.empty()) return;
    for (auto corner = 0; corner < 8; ++corner)
    {
        std::int64_t c[3];
        auto weight = 1.0;
        for (auto k = 0; k < 3; ++k)
        {
            const auto high = (corner >> k) & 1;
            c[k] = std::min<std::int64_t>(i0[k] + high, fluid.dims[k] - 1);
            weight *= high ? u[k] : 1.0 - u[k];
        }
        if (weight == 0) continue;
        const auto index = static_cast<std::size_t>((c[2] * fluid.dims[1] + c[1]) * fluid.dims[0] + c[0]) * 4;
        for (auto k = 0; k < 3; ++k) velocity[k] += weight * fluid.cells[index + static_cast<std::size_t>(k)];
        const auto state = fluid.packed ? gpu::unpackFluidCell(fluid.cells[index + 3]) : gpu::FluidCellState{fluid.cells[index + 3], 0};
        density += weight * state.density;
        temperature += weight * state.temperature;
    }
}
} // namespace world_field_fluids_detail
using namespace world_field_fluids_detail;

bool makeFluid(const Matrix &domainToWorld, const double boxMin[3], const double boxSize[3], const std::uint32_t dims[3],
               const float *cells, Fluid &out)
{
    auto total = std::int64_t{1};
    for (auto k = 0; k < 3; ++k)
    {
        if (dims[k] < 1 || dims[k] > gpu::kLbFluidFieldCpuLimit.axisCells || !std::isfinite(boxMin[k]) || !std::isfinite(boxSize[k]) ||
            boxSize[k] <= 0)
            return false;
        total *= dims[k];
    }
    if (total > gpu::kLbFluidFieldCpuLimit.cells) return false;
    for (const auto value : domainToWorld)
        if (!std::isfinite(value)) return false;
    // Grid coordinates -> domain metres -> world.
    auto gridToDomain = kLbIdentity;
    for (auto k = 0; k < 3; ++k)
    {
        gridToDomain[k * 4 + k] = boxSize[k] / dims[k];
        gridToDomain[k * 4 + 3] = boxMin[k];
    }
    // A Draw Matrix that is scaled to nothing, as at the start of a fluid that grows: every point is one cell outside.
    if (!invert(multiply(domainToWorld, gridToDomain), out.worldToGrid)) out.worldToGrid = {0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, 1};
    for (auto k = 0; k < 3; ++k) out.dims[k] = dims[k];
    out.cells.clear();
    if (!cells) return true;
    out.cells.resize(static_cast<std::size_t>(total) * 4);
    for (std::size_t cell = 0; cell < static_cast<std::size_t>(total); ++cell)
    {
        const auto *in = cells + cell * 4;
        for (auto lane = 0; lane < 4; ++lane)
            if (!std::isfinite(in[lane])) return false;
        // Velocity along the domain axes, turned into world axes by the matrix's linear part.
        const double local[3] = {in[0], in[1], in[2]};
        double world[3];
        transformVector(domainToWorld, local, world);
        auto *target = out.cells.data() + cell * 4;
        for (auto k = 0; k < 3; ++k) target[k] = static_cast<float>(world[k]);
        target[3] = in[3];
    }
    out.packed = true;
    return true;
}

bool internalOnly(const std::vector<std::string> &tags) noexcept
{
    return !tags.empty() && std::all_of(tags.begin(), tags.end(), [](const std::string &tag) { return tagMatches(tag, kLbInternalTag); });
}

void bindFluids(const Definition &definition, const std::vector<std::shared_ptr<const Fluid>> &fluids, EffectId instance,
                const std::vector<std::uint64_t> *scopes, Binding &binding)
{
    const auto depth = std::size_t{definition.localDepth};
    if (definition.selfOnly && depth >= (scopes ? scopes->size() : 1)) return; // this scope cannot read it
    const auto scope = scopes && definition.selfOnly ? (*scopes)[depth] : 0;
    const auto limit = std::min<std::uint32_t>(definition.maxSources, kLbMaxFluidsPerField);
    binding.gpu = definition.gpu;
    for (const auto &fluid : fluids)
    {
        if (definition.excludeSelf && fluid->instance == instance) continue;
        if (definition.selfOnly ? fluid->instance != instance || fluid->scope != scope : internalOnly(fluid->tags)) continue;
        if (!queryMatches(definition.mode, definition.queryTags, fluid->tags)) continue;
        if (binding.fluids.size() >= limit)
        {
            binding.truncated = true;
            break;
        }
        if (fluid->readers) *fluid->readers |= (definition.cpu ? gpu::kLbFluidReadByCpu : 0u) | (definition.gpu ? gpu::kLbFluidReadByGpu : 0u);
        if (fluid->instance.host != instance.host) binding.otherEffects |= 1u << binding.fluids.size();
        binding.fluids.push_back(fluid);
    }
}

void sampleFluids(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                  double velocity[3]) noexcept
{
    auto inside = 0.0, density = 0.0, temperature = 0.0;
    for (const auto &fluid : binding.fluids)
    {
        double g[3];
        transformPoint(fluid->worldToGrid, p, g);
        auto contained = true;
        for (auto k = 0; k < 3 && contained; ++k)
            contained = g[k] >= -kLbFluidFaceCells && g[k] <= static_cast<double>(fluid->dims[k]) + kLbFluidFaceCells;
        if (!contained) continue;
        double v[3], d = 0, t = 0;
        lookup(*fluid, g, v, d, t);
        for (auto k = 0; k < 3; ++k) velocity[k] += v[k];
        density = std::max(density, d);
        temperature += t;
        inside += 1;
    }
    const auto speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    for (auto k = 0; k < 3; ++k)
    {
        force[k] = velocity[k] * binding.strength;
        direction[k] = speed > 0 ? velocity[k] / speed : 0.0;
    }
    result.inside = inside > 0 ? 1 : 0;
    result.count = inside;
    result.distance = inside > 0 ? 0 : binding.radius;
    result.influence = std::min(1.0, density);
    result.density = density;
    result.temperature = temperature;
}

void packFluids(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base, std::vector<FluidGridWant> &wants)
{
    // A Particle Field (Gather) reads on the GPU exactly like a one-grid Collect Libera Fluids.
    out[base] = static_cast<std::uint32_t>(Kind::CollectFluids);
    out[base + 4] = static_cast<std::uint32_t>(binding.fluids.size());
    if (binding.fluids.empty()) return;
    constexpr auto words = std::size_t{world_field_pack::kLbFluidHeaderWords};
    const auto headers = out.size();
    out[base + 5] = static_cast<std::uint32_t>(headers);
    out.resize(headers + binding.fluids.size() * words, 0u);
    for (std::size_t index = 0; index < binding.fluids.size(); ++index)
    {
        const auto &fluid = *binding.fluids[index];
        const auto header = headers + index * words;
        for (std::size_t word = 0; word < 12; ++word) out[header + word] = floatBits(fluid.worldToGrid[word]);
        // The CPU's cells are along the world axes. The engine writes the turn of its own grid (placeFluidGrid).
        for (std::size_t k = 0; k < 3; ++k)
        {
            out[header + 12 + k] = static_cast<std::uint32_t>(fluid.dims[k]);
            out[header + 16 + k * 5] = floatBits(1);
        }
        if (binding.kind == Kind::Gather)
        {
            out[header + 15] = static_cast<std::uint32_t>(out.size());
            out.reserve(out.size() + fluid.cells.size());
            for (const auto value : fluid.cells) out.push_back(floatBits(value));
        }
        else if (fluid.grid != 0 && binding.gpu) wants.push_back({header, &fluid, (binding.otherEffects >> index & 1u) != 0});
    }
}

void packFluidGrids(const std::vector<FluidGridWant> &wants, std::vector<std::uint32_t> &out)
{
    if (wants.empty()) return;
    out[world_field_pack::kLbFluidGridsWord] = static_cast<std::uint32_t>(out.size());
    out.push_back(static_cast<std::uint32_t>(wants.size()));
    for (const auto &want : wants)
    {
        const auto &fluid = *want.fluid;
        out.insert(out.end(), {fluid.grid, static_cast<std::uint32_t>(want.header), want.otherEffect ? 1u : 0u, fluid.gpuDims[0],
            fluid.gpuDims[1], fluid.gpuDims[2], floatBits(fluid.shift[0]), floatBits(fluid.shift[1]), floatBits(fluid.shift[2])});
    }
}
} // namespace liberafx::world_field::detail

namespace liberafx::world_field
{
void markReaders(std::vector<Definition> &definitions, const std::vector<std::uint32_t> &cpuRows) noexcept
{
    for (const auto row : cpuRows)
        for (std::size_t index = 0; index < definitions.size(); ++index)
            if (row == kLbNoField || row == index) definitions[index].cpu = true;
    auto changed = true;
    const auto read = [&](std::uint32_t row, bool cpu, bool gpu) {
        if (row >= definitions.size()) return;
        auto &target = definitions[row];
        changed = changed || (cpu && !target.cpu) || (gpu && !target.gpu);
        target.cpu = target.cpu || cpu;
        target.gpu = target.gpu || gpu;
    };
    while (changed)
    {
        changed = false;
        for (std::size_t index = 0; index < definitions.size(); ++index)
        {
            const auto &definition = definitions[index];
            if (definition.kind == Kind::Simulation) read(definition.source, true, false);
            if (definition.kind != Kind::Composite) continue;
            read(definition.first, definition.cpu, definition.gpu);
            for (const auto &step : definition.steps)
            {
                read(step.b, definition.cpu, definition.gpu);
                read(step.weight, definition.cpu, definition.gpu);
            }
        }
    }
}
} // namespace liberafx::world_field
