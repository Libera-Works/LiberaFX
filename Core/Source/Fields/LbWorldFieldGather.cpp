#include "LbWorldFieldGather.h"
#include "LbWorldFieldFluids.h"
#include "liberafx/engine/Fields/LbParticleField.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <tuple>

// Particle Field (#120, docs/design/field-kinds.md §10.6). A CPU source scatters the particles the frame captured at
// its start (the previous frame's positions, so a system that reads its own Field reads last frame's grid: one frame
// late). A GPU source's grid comes from the engine's gather pass, read back 2-3 frames late. Both are fixed-point sums
// (liberafx/engine/Fields/LbParticleField.h), so neither depends on the order particles are added in.
namespace liberafx::world_field
{
namespace pf = liberafx::particle_field;

void Frame::addGatherValues(std::uint32_t field, std::vector<double> &&values)
{
    if (sourceCount_ == 0 || values.size() != sources_[sourceCount_ - 1].points.size()) return;
    sources_[sourceCount_ - 1].gatherValues.emplace_back(field, std::move(values));
}

auto Frame::gatherValues() -> std::vector<double>
{
    if (spareValues_.empty()) return {};
    auto values = std::move(spareValues_.back());
    spareValues_.pop_back();
    values.clear();
    return values;
}

void Frame::addParticleGrid(std::shared_ptr<const ParticleGrid> grid)
{
    if (grid) particleGrids_.push_back(std::move(grid));
}

std::shared_ptr<const Fluid> Frame::gather(const Definition &definition, std::uint32_t field, EffectId instance,
                                           const Matrix &world, bool &truncated)
{
    double boxMin[3];
    std::uint32_t dims[3];
    detail::gatherBox(definition, world, boxMin, dims);
    for (const auto &cached : gathered_)
        if (cached.instance == instance && cached.field == field && cached.grid)
        {
            double g[3];
            transformPoint(cached.grid->worldToGrid, boxMin, g);
            if (std::abs(g[0]) + std::abs(g[1]) + std::abs(g[2]) > 1e-6) continue; // another bind world
            truncated = truncated || cached.truncated;
            return cached.grid;
        }
    auto cut = false;
    const auto total = static_cast<std::size_t>(dims[0]) * dims[1] * dims[2];
    gatherScratch_.kept.reuse(gatherScratch_.cells, gatherScratch_.density, gatherScratch_.items);
    auto &cells = gatherScratch_.cells;
    cells.assign(total * pf::kLbWordsPerCell, 0u);
    if (definition.gatherSource == GatherSource::Cpu)
        detail::gatherCpu(definition, field, sources_.data(), sourceCount_, instance, boxMin, dims, gatherScratch_.items, cells, cut);
    else
        // Every GPU system instance of this effect that feeds this row: integer sums, so the order does not matter.
        for (const auto &grid : particleGrids_)
        {
            if (grid->instance != instance || grid->field != field) continue;
            if (grid->collected) *grid->collected = true;
            if (grid->dims[0] != dims[0] || grid->dims[1] != dims[1] || grid->dims[2] != dims[2] || grid->cells.size() != cells.size())
                continue; // a grid of another package (live restart): skipped until the engine sends the new one
            for (std::size_t i = 0; i < cells.size(); ++i) cells[i] += grid->cells[i];
        }
    auto resolved = std::shared_ptr<Fluid>{};
    while (!resolved && !spareGrids_.empty())
    {
        if (spareGrids_.back().use_count() == 1) resolved = std::move(spareGrids_.back());
        spareGrids_.pop_back();
    }
    std::atomic_thread_fence(std::memory_order_acquire); // the last reader may have been another thread
    if (!resolved) resolved = std::make_shared<Fluid>();
    detail::resolveGather(definition, boxMin, dims, cells, gatherScratch_.density, *resolved);
    gathered_.push_back({instance, field, cut, resolved});
    truncated = truncated || cut;
    return resolved;
}
} // namespace liberafx::world_field

namespace liberafx::world_field::detail
{
void gatherBox(const Definition &definition, const Matrix &world, double boxMin[3], std::uint32_t dims[3]) noexcept
{
    if (!pf::gridDims(definition.extent.data(), definition.cell, dims)) dims[0] = dims[1] = dims[2] = 1;
    double center[3];
    transformPoint(world, definition.offset.data(), center);
    for (auto axis = 0; axis < 3; ++axis) boxMin[axis] = center[axis] - 0.5 * definition.cell * dims[axis];
}

void gatherCpu(const Definition &definition, std::uint32_t field, const SourceSet *sources, std::size_t sourceCount,
               EffectId instance, const double boxMin[3], const std::uint32_t dims[3], std::vector<GatherItem> &items,
               std::vector<std::uint32_t> &cells, bool &truncated)
{
    for (std::size_t index = 0; index < sourceCount; ++index)
    {
        const auto &source = sources[index];
        if (source.instance != instance || definition.queryTags.empty() || !queryMatches(QueryMode::Any, definition.queryTags, *source.tags))
            continue;
        if (source.collected) *source.collected = true;
        for (std::size_t point = 0; point < source.points.size() / 3; ++point)
            items.push_back({point < source.ids.size() ? source.ids[point] : point, static_cast<std::uint32_t>(index),
                             static_cast<std::uint32_t>(point)});
    }
    // At most kLbMaxParticles: the lowest ids (then the capture order) first.
    auto order = [](const GatherItem &a, const GatherItem &b) { return std::tie(a.id, a.source, a.point) < std::tie(b.id, b.source, b.point); };
    if (items.size() > pf::kLbMaxParticles)
    {
        std::nth_element(items.begin(), items.begin() + pf::kLbMaxParticles, items.end(), order);
        items.resize(pf::kLbMaxParticles);
        truncated = true;
    }
    const auto channel = static_cast<pf::Channel>(definition.gatherChannel);
    const auto hasValue = channel != pf::Channel::Density;
    for (const auto &item : items)
    {
        const auto &source = sources[item.source];
        const auto *p = &source.points[static_cast<std::size_t>(item.point) * 3];
        float g[3], value[3]{};
        for (auto axis = 0; axis < 3; ++axis) g[axis] = static_cast<float>((p[axis] - boxMin[axis]) / definition.cell);
        if (hasValue)
            for (const auto &[row, values] : source.gatherValues)
                if (row == field)
                    for (auto lane = 0; lane < 3; ++lane)
                        value[lane] = static_cast<float>(values[static_cast<std::size_t>(item.point) * 3 + static_cast<std::size_t>(lane)]);
        pf::scatter(g, value, hasValue, dims, cells.data());
    }
}

void resolveGather(const Definition &definition, const double boxMin[3], const std::uint32_t dims[3],
                   const std::vector<std::uint32_t> &cells, std::vector<double> &density, Fluid &fluid)
{
    auto memory = std::move(fluid.cells);
    fluid = {};
    fluid.cells = std::move(memory);
    const auto total = static_cast<std::size_t>(dims[0]) * dims[1] * dims[2];
    fluid.dims = {dims[0], dims[1], dims[2]};
    fluid.worldToGrid = kLbIdentity;
    for (auto axis = 0; axis < 3; ++axis)
    {
        fluid.worldToGrid[static_cast<std::size_t>(axis) * 5] = 1.0 / definition.cell;
        fluid.worldToGrid[static_cast<std::size_t>(axis) * 4 + 3] = -boxMin[axis] / definition.cell;
    }
    const auto full = definition.fullDensity > 0 ? definition.fullDensity : 1.0;
    density.resize(total);
    for (std::size_t cell = 0; cell < total; ++cell)
        density[cell] = static_cast<double>(cells[cell * pf::kLbWordsPerCell]) / pf::kLbWeightScale / full;
    fluid.cells.assign(total * 4, 0.0f);
    const auto channel = static_cast<pf::Channel>(definition.gatherChannel);
    auto at = [&](std::int64_t x, std::int64_t y, std::int64_t z) -> double {
        if (x < 0 || y < 0 || z < 0 || x >= dims[0] || y >= dims[1] || z >= dims[2]) return 0.0; // nothing outside the box
        return density[static_cast<std::size_t>(x + dims[0] * (y + dims[1] * z))];
    };
    for (std::int64_t z = 0; z < dims[2]; ++z)
        for (std::int64_t y = 0; y < dims[1]; ++y)
            for (std::int64_t x = 0; x < dims[0]; ++x)
            {
                const auto cell = static_cast<std::size_t>(x + dims[0] * (y + dims[1] * z));
                auto *out = &fluid.cells[cell * 4];
                const auto rho = density[cell];
                out[3] = static_cast<float>(rho);
                if (channel == pf::Channel::Density)
                {
                    // Down the gradient (per metre): away from crowded cells.
                    const auto scale = -0.5 / definition.cell;
                    out[0] = static_cast<float>((at(x + 1, y, z) - at(x - 1, y, z)) * scale);
                    out[1] = static_cast<float>((at(x, y + 1, z) - at(x, y - 1, z)) * scale);
                    out[2] = static_cast<float>((at(x, y, z + 1) - at(x, y, z - 1)) * scale);
                    continue;
                }
                const auto weight = static_cast<double>(cells[cell * pf::kLbWordsPerCell]);
                if (weight <= 0) continue;
                // Mean value = (sum / kLbValueScale) / (weight / kLbWeightScale), faded below full density.
                const auto fade = std::min(1.0, rho) * pf::kLbWeightScale / (pf::kLbValueScale * weight);
                for (auto lane = 0; lane < 3; ++lane)
                {
                    auto sum = std::int32_t{};
                    std::memcpy(&sum, &cells[cell * pf::kLbWordsPerCell + 1 + static_cast<std::size_t>(lane)], sizeof sum);
                    out[lane] = static_cast<float>(sum * fade);
                }
            }
}
} // namespace liberafx::world_field::detail
