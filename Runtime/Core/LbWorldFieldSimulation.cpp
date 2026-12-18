// Simulation Fields (docs/design/field-kinds.md): the velocity grid's step.
#include "LbWorldFieldKinds.h"
#include "liberafx/math/LbDeterministicMath.h"

#include <algorithm>
#include <cmath>

// #298: the grids of one step carry a border of one cell on every side, so the loops over the cells have no bounds
// tests and read their neighbours at fixed distances. The border holds what a test at the wall gave before: still air
// (0) for velocities, the wall cell's own value for the pressure. Every value is computed by the same operations in the
// same order as without the border, so the bits are the same.
namespace liberafx::world_field::detail
{
namespace world_field_simulation_detail
{
struct Grid final
{
    std::array<std::int64_t, 3> dims{};
    std::array<double, 3> origin{};
    double cell = 1;

    // Cells with the border, and the first inner cell of row (y, z) there.
    std::size_t row() const noexcept { return static_cast<std::size_t>(dims[0] + 2); }
    std::size_t layer() const noexcept { return row() * static_cast<std::size_t>(dims[1] + 2); }
    std::size_t bordered() const noexcept { return layer() * static_cast<std::size_t>(dims[2] + 2); }
    std::size_t at(std::int64_t y, std::int64_t z) const noexcept
    {
        return layer() * static_cast<std::size_t>(z + 1) + row() * static_cast<std::size_t>(y + 1) + 1;
    }
};

// Where a world position falls between two cell centres of one axis.
struct Between final
{
    std::size_t low = 0, high = 0; // cell indices
    double weight[2]{};
};

Between between(const Grid &grid, double p, int axis) noexcept
{
    const auto last = grid.dims[axis] - 1;
    auto u = std::clamp((p - grid.origin[axis]) / grid.cell - 0.5, 0.0, static_cast<double>(last));
    // u >= 0, so the cast is the floor; the clamp keeps a position that is not a number inside the grid.
    const auto low = std::clamp<std::int64_t>(static_cast<std::int64_t>(u), 0, last);
    u -= static_cast<double>(low);
    return {static_cast<std::size_t>(low), static_cast<std::size_t>(std::min<std::int64_t>(low + 1, last)), {1.0 - u, u}};
}

// Trilinear lookup of xyz-per-cell values (no border) at a world position.
void lookup(const Grid &grid, const float *values, const double p[3], double out[3]) noexcept
{
    const auto x = between(grid, p[0], 0), y = between(grid, p[1], 1), z = between(grid, p[2], 2);
    const auto width = static_cast<std::size_t>(grid.dims[0]), height = static_cast<std::size_t>(grid.dims[1]);
    out[0] = out[1] = out[2] = 0;
    for (auto corner = 0; corner < 8; ++corner)
    {
        const auto weight = x.weight[corner & 1] * y.weight[(corner >> 1) & 1] * z.weight[(corner >> 2) & 1];
        if (weight == 0) continue;
        const auto *value = values +
            ((((corner & 4) != 0 ? z.high : z.low) * height + ((corner & 2) != 0 ? y.high : y.low)) * width +
             ((corner & 1) != 0 ? x.high : x.low)) * 3;
        for (auto k = 0; k < 3; ++k) out[k] += value[k] * weight;
    }
}

// The pressure's border repeats the wall cells (only faces are read).
void repeatWalls(const Grid &grid, double *values) noexcept
{
    const auto width = static_cast<std::size_t>(grid.dims[0]);
    const auto row = grid.row(), layer = grid.layer();
    for (std::int64_t z = 0; z < grid.dims[2]; ++z)
    {
        for (std::int64_t y = 0; y < grid.dims[1]; ++y)
        {
            auto *line = values + grid.at(y, z);
            line[-1] = line[0];
            line[width] = line[width - 1];
        }
        std::copy_n(values + grid.at(0, z), width, values + grid.at(0, z) - row);
        std::copy_n(values + grid.at(grid.dims[1] - 1, z), width, values + grid.at(grid.dims[1] - 1, z) + row);
    }
    for (std::int64_t y = 0; y < grid.dims[1]; ++y)
    {
        std::copy_n(values + grid.at(y, 0), width, values + grid.at(y, 0) - layer);
        std::copy_n(values + grid.at(y, grid.dims[2] - 1), width, values + grid.at(y, grid.dims[2] - 1) + layer);
    }
}

// Removes the divergence of the bordered velocity `moved` (Jacobi pressure solve) and writes the result to velocity.
void project(const Grid &grid, const float *moved, float *velocity, SimulationScratch &scratch)
{
    const auto width = static_cast<std::size_t>(grid.dims[0]);
    const auto row = grid.row(), layer = grid.layer();
    scratch.divergence.assign(grid.bordered(), 0.0);
    scratch.pressure.assign(grid.bordered(), 0.0);
    scratch.next.assign(grid.bordered(), 0.0);
    const auto rows = [&](auto &&body) {
        for (std::int64_t z = 0; z < grid.dims[2]; ++z)
            for (std::int64_t y = 0; y < grid.dims[1]; ++y) body(y, z);
    };
    rows([&](std::int64_t y, std::int64_t z) {
        const auto *v = moved + grid.at(y, z) * 3;
        const auto *above = v + row * 3, *below = v - row * 3, *front = v + layer * 3, *back = v - layer * 3;
        auto *out = scratch.divergence.data() + grid.at(y, z);
        for (std::size_t x = 0; x < width; ++x)
        {
            const auto *here = v + x * 3;
            out[x] = 0.5 * (static_cast<double>(here[3]) - static_cast<double>(*(here - 3)) + static_cast<double>(above[x * 3 + 1]) -
                            static_cast<double>(below[x * 3 + 1]) + static_cast<double>(front[x * 3 + 2]) -
                            static_cast<double>(back[x * 3 + 2]));
        }
    });
    for (auto iteration = 0; iteration < 20; ++iteration)
    {
        repeatWalls(grid, scratch.pressure.data());
        rows([&](std::int64_t y, std::int64_t z) {
            const auto *p = scratch.pressure.data() + grid.at(y, z);
            const auto *left = p - 1, *right = p + 1, *below = p - row, *above = p + row, *back = p - layer, *front = p + layer;
            const auto *d = scratch.divergence.data() + grid.at(y, z);
            auto *out = scratch.next.data() + grid.at(y, z);
            for (std::size_t x = 0; x < width; ++x)
                out[x] = (left[x] + right[x] + below[x] + above[x] + back[x] + front[x] - d[x]) / 6.0;
        });
        scratch.pressure.swap(scratch.next);
    }
    repeatWalls(grid, scratch.pressure.data());
    auto *to = velocity;
    rows([&](std::int64_t y, std::int64_t z) {
        const auto *p = scratch.pressure.data() + grid.at(y, z);
        const auto *left = p - 1, *right = p + 1, *below = p - row, *above = p + row, *back = p - layer, *front = p + layer;
        const auto *v = moved + grid.at(y, z) * 3;
        for (std::size_t x = 0; x < width; ++x)
        {
            to[x * 3 + 0] = v[x * 3 + 0] - static_cast<float>(0.5 * (right[x] - left[x]));
            to[x * 3 + 1] = v[x * 3 + 1] - static_cast<float>(0.5 * (above[x] - below[x]));
            to[x * 3 + 2] = v[x * 3 + 2] - static_cast<float>(0.5 * (front[x] - back[x]));
        }
        to += width * 3;
    });
}

// One step of dt seconds of the velocity grid v (xyz per cell, x fastest).
void step(const Definition &definition, const Grid &grid, const View &world, double dt, std::vector<float> &v, SimulationScratch &scratch)
{
    const auto width = static_cast<std::size_t>(grid.dims[0]);
    for (auto axis = 0; axis < 3; ++axis)
    {
        scratch.center[axis].resize(static_cast<std::size_t>(grid.dims[axis]));
        for (std::int64_t i = 0; i < grid.dims[axis]; ++i)
            scratch.center[axis][static_cast<std::size_t>(i)] = grid.origin[axis] + (static_cast<double>(i) + 0.5) * grid.cell;
    }
    const auto &cx = scratch.center[0], &cy = scratch.center[1], &cz = scratch.center[2];
    const auto rows = [&](auto &&body) {
        auto at = std::size_t{};
        for (std::int64_t z = 0; z < grid.dims[2]; ++z)
            for (std::int64_t y = 0; y < grid.dims[1]; ++y, at += width * 3) body(y, z, at);
    };
    // 1. The source Field's force accelerates each cell.
    if (definition.source != kLbNoField)
        rows([&](std::int64_t y, std::int64_t z, std::size_t at) {
            for (std::size_t x = 0; x < width; ++x)
            {
                const double c[3] = {cx[x], cy[static_cast<std::size_t>(y)], cz[static_cast<std::size_t>(z)]};
                const auto s = sample(world, definition.source, c, NeedForce);
                for (auto k = 0; k < 3; ++k) v[at + x * 3 + k] += static_cast<float>(s.force[k] * dt);
            }
        });
    // 2. Semi-Lagrangian advection: each cell takes the velocity from where it came from.
    scratch.moved.assign(grid.bordered() * 3, 0.0f);
    rows([&](std::int64_t y, std::int64_t z, std::size_t at) {
        const auto *from = v.data() + at;
        auto *out = scratch.moved.data() + grid.at(y, z) * 3;
        for (std::size_t x = 0; x < width; ++x)
        {
            const double p[3] = {cx[x] - from[x * 3] * dt, cy[static_cast<std::size_t>(y)] - from[x * 3 + 1] * dt,
                                 cz[static_cast<std::size_t>(z)] - from[x * 3 + 2] * dt};
            double value[3];
            lookup(grid, v.data(), p, value);
            for (auto k = 0; k < 3; ++k) out[x * 3 + k] = static_cast<float>(value[k]);
        }
    });
    // 3. Diffusion: a share of each cell moves toward the mean of its neighbours (walls read as still air).
    const auto spread = std::clamp(definition.diffusion, 0.0, 1.0);
    const auto fluid = definition.solver == Solver::Fluid;
    if (fluid) scratch.spread.assign(grid.bordered() * 3, 0.0f);
    rows([&](std::int64_t y, std::int64_t z, std::size_t at) {
        const auto *m = scratch.moved.data() + grid.at(y, z) * 3;
        const auto *left = m - 3, *right = m + 3, *below = m - grid.row() * 3, *above = m + grid.row() * 3;
        const auto *back = m - grid.layer() * 3, *front = m + grid.layer() * 3;
        auto *out = fluid ? scratch.spread.data() + grid.at(y, z) * 3 : v.data() + at;
        for (std::size_t i = 0; i < width * 3; ++i)
        {
            const auto mean = (static_cast<double>(left[i]) + static_cast<double>(right[i]) + static_cast<double>(below[i]) +
                               static_cast<double>(above[i]) + static_cast<double>(back[i]) + static_cast<double>(front[i])) / 6.0;
            out[i] = static_cast<float>(m[i] + (mean - m[i]) * spread);
        }
    });
    // 4. Fluid: remove the divergence, so the wind swirls around instead of piling up.
    if (fluid) project(grid, scratch.spread.data(), v.data(), scratch);
    // 5. Decay.
    if (definition.decay > 0)
    {
        const auto keep = static_cast<float>(liberafx::math::deterministic::exp(-dt / definition.decay));
        for (auto &value : v) value *= keep;
    }
    for (auto &value : v)
        if (!std::isfinite(value)) value = 0;
}

// A baked Field Sequence: the frame for this time (linear between frames) fills the same grid the live solver fills,
// so CPU sampling and the GPU grid block are unchanged.
void readBaked(const bake::Data &baked, Binding &binding, double time)
{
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
}
} // namespace world_field_simulation_detail
using namespace world_field_simulation_detail;

void stepSimulation(const Definition &definition, Binding &binding, Memory *memory, const View &world, double time,
                    SimulationScratch &scratch)
{
    if (definition.solver == Solver::Baked && definition.baked)
    {
        readBaked(*definition.baked, binding, time);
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
    if (dt > 0) step(definition, grid, world, dt, v, scratch);
    binding.linger = v;
}
} // namespace liberafx::world_field::detail
