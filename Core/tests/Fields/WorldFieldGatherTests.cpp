#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldGather.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include <algorithm>
#include "../TestCheck.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

// Particle Field (#120, docs/design/field-kinds.md §10.6): fixed-point cloud-in-cell gathering on the CPU, the same
// sums from GPU grids, the readers' values (Density pushes away, Velocity carries the mean) and the GPU pack.
namespace wf = liberafx::world_field;
namespace pf = liberafx::particle_field;

namespace
{
bool near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) <= tolerance; }

const std::string kTag = "_libera.gather.g0";

wf::Definition gather(std::uint8_t channel, wf::GatherSource source = wf::GatherSource::Cpu)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::Gather;
    definition.gatherSource = source;
    definition.gatherChannel = channel;
    if (source == wf::GatherSource::Cpu) definition.queryTags = {kTag};
    definition.extent = {2, 2, 2};
    definition.cell = 0.5; // 8 x 8 x 8 cells over [-2, 2]^3
    definition.strength = 1;
    definition.fullDensity = 1;
    return definition;
}

// The GPU kernel's arithmetic (GpuFieldGather.lsl LiberaGpuFieldGatherScatter), written out as the shader does it.
void shaderScatter(const float g[3], const float value[3], bool hasValue, const std::uint32_t dims[3], std::vector<std::uint32_t> &cells)
{
    if (!(g[0] >= -1.0f && g[1] >= -1.0f && g[2] >= -1.0f && g[0] <= float(dims[0]) + 1.0f && g[1] <= float(dims[1]) + 1.0f &&
          g[2] <= float(dims[2]) + 1.0f))
        return;
    const float u[3] = {g[0] - 0.5f, g[1] - 0.5f, g[2] - 0.5f};
    const float b[3] = {std::floor(u[0]), std::floor(u[1]), std::floor(u[2])};
    const float f[3] = {u[0] - b[0], u[1] - b[1], u[2] - b[2]};
    for (std::uint32_t corner = 0u; corner < 8u; ++corner)
    {
        const auto hx = corner & 1u, hy = (corner >> 1u) & 1u, hz = (corner >> 2u) & 1u;
        const int cx = int(b[0]) + int(hx), cy = int(b[1]) + int(hy), cz = int(b[2]) + int(hz);
        if (cx < 0 || cy < 0 || cz < 0 || cx >= int(dims[0]) || cy >= int(dims[1]) || cz >= int(dims[2])) continue;
        const float wx = hx == 1u ? f[0] : 1.0f - f[0];
        const float wy = hy == 1u ? f[1] : 1.0f - f[1];
        const float wz = hz == 1u ? f[2] : 1.0f - f[2];
        const float w = wx * wy * wz;
        const auto wq = std::uint32_t(std::floor(w * 32768.0f + 0.5f));
        if (wq == 0u) continue;
        const auto at = (std::uint32_t(cx) + dims[0] * (std::uint32_t(cy) + dims[1] * std::uint32_t(cz))) * 4u;
        cells[at] += wq;
        if (!hasValue) continue;
        for (auto lane = 0; lane < 3; ++lane)
            cells[at + 1 + lane] += std::uint32_t(int(std::floor(std::clamp(value[lane], -511.0f, 511.0f) * w * 64.0f + 0.5f)));
    }
}

void orderIndependentAndShaderParity()
{
    const std::uint32_t dims[3] = {8, 8, 8};
    auto rng = std::mt19937{7};
    auto uniform = std::uniform_real_distribution<float>{-1.0f, 9.0f};
    auto speed = std::uniform_real_distribution<float>{-600.0f, 600.0f};
    struct P { float g[3], v[3]; };
    auto particles = std::vector<P>(5000);
    for (auto &p : particles)
        for (auto k = 0; k < 3; ++k) { p.g[k] = uniform(rng); p.v[k] = speed(rng); }
    auto forward = std::vector<std::uint32_t>(512 * 4), backward = forward, shader = forward;
    for (const auto &p : particles) pf::scatter(p.g, p.v, true, dims, forward.data());
    for (auto it = particles.rbegin(); it != particles.rend(); ++it) pf::scatter(it->g, it->v, true, dims, backward.data());
    for (const auto &p : particles) shaderScatter(p.g, p.v, true, dims, shader);
    LIBERAFX_CHECK(forward == backward);
    LIBERAFX_CHECK(forward == shader);
    // A particle exactly at a cell centre puts all its weight there.
    auto one = std::vector<std::uint32_t>(512 * 4);
    const float centre[3] = {2.5f, 3.5f, 4.5f}, velocity[3] = {1, -2, 1000};
    pf::scatter(centre, velocity, true, dims, one.data());
    const auto at = (2 + 8 * (3 + 8 * 4)) * 4;
    LIBERAFX_CHECK(one[at] == 32768u);
    LIBERAFX_CHECK(static_cast<std::int32_t>(one[at + 1]) == 64 && static_cast<std::int32_t>(one[at + 2]) == -128);
    LIBERAFX_CHECK(static_cast<std::int32_t>(one[at + 3]) == 511 * 64); // clamped to the value limit
    // The worst case stays inside int32: 65536 particles at the limit in one cell.
    LIBERAFX_CHECK(static_cast<double>(pf::kLbMaxParticles) * pf::kLbValueLimit * pf::kLbValueScale < 2147483648.0);
    LIBERAFX_CHECK(static_cast<double>(pf::kLbMaxParticles) * pf::kLbWeightScale <= 2147483648.0);
}

void gridHelpers()
{
    std::uint32_t dims[3];
    const double half[3] = {2, 1, 0.1};
    LIBERAFX_CHECK(pf::gridDims(half, 0.5, dims) && dims[0] == 8 && dims[1] == 4 && dims[2] == 1);
    const double wide[3] = {40, 1, 1}, big[3] = {15, 15, 15};
    LIBERAFX_CHECK(!pf::gridDims(wide, 0.5, dims)); // 160 cells along x
    LIBERAFX_CHECK(!pf::gridDims(big, 0.5, dims));  // 60^3 cells
    // Simulation -> grid: a draw matrix moving the system by (1, 0, 0), box min (-2, -2, -2), cell 0.5.
    const double draw[16] = {1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, boxMin[3] = {-2, -2, -2};
    float rows[12];
    LIBERAFX_CHECK(pf::gridFromSimulation(draw, boxMin, 0.5, rows));
    LIBERAFX_CHECK(near(rows[0], 2) && near(rows[3], 6) && near(rows[5], 2) && near(rows[7], 4) && near(rows[11], 4));
}

// Points at x = -1 moving +x at 3 m/s and x = +1 moving -x at 1 m/s, in the CPU source with the Field's tag.
void addSources(wf::Frame &frame, std::uintptr_t instance, bool *collected)
{
    static const std::vector<std::string> tags = {kTag};
    auto points = std::vector<double>{}, values = std::vector<double>{};
    auto ids = std::vector<std::uint64_t>{};
    for (auto i = 0; i < 40; ++i)
    {
        const auto left = i < 20;
        points.insert(points.end(), {left ? -1.0 : 1.0, 0.0, 0.0});
        values.insert(values.end(), {left ? 3.0 : -1.0, 0.0, 0.0});
        ids.push_back(static_cast<std::uint64_t>(i + 1));
    }
    frame.addSource(instance, 1, tags, std::move(points), std::move(ids), collected);
    frame.addGatherValues(0, std::move(values));
}

void cpuVelocity()
{
    auto frame = wf::Frame{};
    auto collected = false;
    addSources(frame, 11, &collected);
    const auto definitions = std::vector<wf::Definition>{gather(1)};
    const auto *view = frame.bind(&frame, 11, definitions, wf::kLbIdentity, 0);
    LIBERAFX_CHECK(collected);
    const double left[3] = {-1, 0, 0}, right[3] = {1, 0, 0}, away[3] = {-1.9, 1.9, 0};
    const auto a = wf::sample(*view, 0, left), b = wf::sample(*view, 0, right), c = wf::sample(*view, 0, away);
    LIBERAFX_CHECK(a.inside == 1 && a.influence == 1); // 20 particles a cell, full density 1
    LIBERAFX_CHECK(near(a.velocity[0], 3, 0.05) && near(a.force[0], 3, 0.05));
    LIBERAFX_CHECK(near(b.velocity[0], -1, 0.05));
    LIBERAFX_CHECK(c.influence < 1e-6 && near(c.force[0], 0));
    // Another instance's consumer does not see these particles.
    auto other = wf::Frame{};
    addSources(other, 12, nullptr);
    const auto *empty = other.bind(&other, 11, definitions, wf::kLbIdentity, 0);
    LIBERAFX_CHECK(wf::sample(*empty, 0, left).influence == 0);
}

void cpuDensityPushesAway()
{
    auto frame = wf::Frame{};
    static const std::vector<std::string> tags = {kTag};
    auto points = std::vector<double>{};
    auto ids = std::vector<std::uint64_t>{};
    for (auto i = 0; i < 50; ++i) { points.insert(points.end(), {0.0, 0.0, 0.0}); ids.push_back(i + 1); }
    frame.addSource(3, 1, tags, std::move(points), std::move(ids));
    auto definition = gather(0);
    definition.fullDensity = 10;
    const auto definitions = std::vector<wf::Definition>{definition};
    const auto *view = frame.bind(&frame, 3, definitions, wf::kLbIdentity, 0);
    const double east[3] = {0.6, 0, 0}, west[3] = {-0.6, 0.1, 0}, up[3] = {0, 0.7, 0};
    LIBERAFX_CHECK(wf::sample(*view, 0, east).force[0] > 0.5);
    LIBERAFX_CHECK(wf::sample(*view, 0, west).force[0] < -0.5);
    LIBERAFX_CHECK(wf::sample(*view, 0, up).force[1] > 0.5);
}

void limitAndCache()
{
    auto frame = wf::Frame{};
    static const std::vector<std::string> tags = {kTag};
    auto points = std::vector<double>{};
    auto ids = std::vector<std::uint64_t>{};
    for (std::uint64_t i = 0; i < pf::kLbMaxParticles + 10; ++i) { points.insert(points.end(), {0.0, 0.0, 0.0}); ids.push_back(i); }
    frame.addSource(5, 1, tags, std::move(points), std::move(ids));
    const auto definitions = std::vector<wf::Definition>{gather(0)};
    LIBERAFX_CHECK(frame.bind(&frame, 5, definitions, wf::kLbIdentity, 0)->bindings->at(0).truncated);
    int consumerB = 0;
    const auto *view = frame.bind(&consumerB, 5, definitions, wf::kLbIdentity, 0); // reuses the grid gathered this frame
    LIBERAFX_CHECK(view->bindings->at(0).truncated);
    const auto &fluid = *view->bindings->at(0).fluids.at(0);
    // The centre point sits on the corner of 8 cells: each takes an eighth of 65536 particles.
    auto total = 0.0;
    for (std::size_t cell = 0; cell < fluid.cells.size() / 4; ++cell) total += fluid.cells[cell * 4 + 3];
    LIBERAFX_CHECK(near(total, pf::kLbMaxParticles, 1));
}

void gpuGridMatchesCpu()
{
    // The same 40 particles, gathered by "the GPU" (the shader arithmetic) into a grid handed over by the engine.
    auto definition = gather(1);
    double boxMin[3];
    std::uint32_t dims[3];
    wf::detail::gatherBox(definition, wf::kLbIdentity, boxMin, dims);
    auto grid = std::make_shared<wf::ParticleGrid>();
    grid->instance = 21;
    grid->field = 0;
    grid->dims = {dims[0], dims[1], dims[2]};
    grid->cells.assign(static_cast<std::size_t>(dims[0]) * dims[1] * dims[2] * 4, 0u);
    for (auto i = 0; i < 40; ++i)
    {
        const auto left = i < 20;
        const float g[3] = {float(((left ? -1.0 : 1.0) - boxMin[0]) / definition.cell), float((0 - boxMin[1]) / definition.cell),
                            float((0 - boxMin[2]) / definition.cell)};
        const float v[3] = {left ? 3.0f : -1.0f, 0, 0};
        shaderScatter(g, v, true, dims, grid->cells);
    }
    bool collected = false;
    grid->collected = &collected;
    auto gpuFrame = wf::Frame{};
    gpuFrame.addParticleGrid(grid);
    auto gpuDefinition = gather(1, wf::GatherSource::Gpu);
    const auto *gpu = gpuFrame.bind(&gpuFrame, 21, std::vector<wf::Definition>{gpuDefinition}, wf::kLbIdentity, 0);
    LIBERAFX_CHECK(collected);
    auto cpuFrame = wf::Frame{};
    addSources(cpuFrame, 21, nullptr);
    const auto *cpu = cpuFrame.bind(&cpuFrame, 21, std::vector<wf::Definition>{definition}, wf::kLbIdentity, 0);
    LIBERAFX_CHECK(gpu->bindings->at(0).fluids.at(0)->cells == cpu->bindings->at(0).fluids.at(0)->cells); // bitwise the same grid
    // A grid of another size (another package) is ignored.
    auto stale = std::make_shared<wf::ParticleGrid>(*grid);
    stale->dims = {1, 1, 1};
    stale->cells.assign(4, 1000000u);
    auto mixed = wf::Frame{};
    mixed.addParticleGrid(grid);
    mixed.addParticleGrid(stale);
    const auto *both = mixed.bind(&mixed, 21, std::vector<wf::Definition>{gpuDefinition}, wf::kLbIdentity, 0);
    LIBERAFX_CHECK(both->bindings->at(0).fluids.at(0)->cells == cpu->bindings->at(0).fluids.at(0)->cells);
}

void packsAsFluid()
{
    auto frame = wf::Frame{};
    addSources(frame, 9, nullptr);
    const auto definitions = std::vector<wf::Definition>{gather(1)};
    const auto *view = frame.bind(&frame, 9, definitions, wf::kLbIdentity, 0);
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    const auto base = wf::kLbPackHeaderWords;
    LIBERAFX_CHECK(words[base] == static_cast<std::uint32_t>(wf::Kind::CollectFluids));
    LIBERAFX_CHECK(words[base + 4] == 1);
    const auto header = words[base + 5];
    LIBERAFX_CHECK(words[header + 12] == 8 && words[header + 13] == 8 && words[header + 14] == 8);
}
} // namespace

int main()
{
    orderIndependentAndShaderParity();
    gridHelpers();
    cpuVelocity();
    cpuDensityPushesAway();
    limitAndCache();
    gpuGridMatchesCpu();
    packsAsFluid();
    return 0;
}
