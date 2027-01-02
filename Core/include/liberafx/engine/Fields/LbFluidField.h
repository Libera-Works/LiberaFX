#pragma once

#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"

#include <cmath>
#include <cstdint>
#include <cstring>

// Fluid Field (docs/design/field-kinds.md §7.1): the coarse grid a Fluid 2D / 3D simulation reduces
// for World Fields (its FieldGrid kernel, written into the Divergence scratch after a frame's steps)
// and how engines hand it to libera_spawnable_host_set_fluid_field_source.
namespace liberafx::gpu {

struct FluidFieldGrid {
    std::uint32_t factor = 1;          // fine cells per coarse cell along each axis
    std::uint32_t dims[3] = {1, 1, 1}; // coarse cells
    double boxMin[3] = {0, 0, 0};      // domain metres
    double boxSize[3] = {1, 1, 1};
    [[nodiscard]] std::uint32_t cellCount() const noexcept { return dims[0] * dims[1] * dims[2]; }
};

// A coarse cell is 4 floats: the velocity, then density and temperature together in the bits of the fourth. Each is a number
// of 15 bits (0 to 65504, 11 bits exact), below a bit that keeps the float an ordinary one, so copies and read-backs keep it.
// The same as LiberaWorldFieldPackDensity / LiberaWorldFieldUnpackDensity (WorldField.lsl).
struct FluidCellState { float density = 0, temperature = 0; };
inline auto packFluidCell(const FluidCellState& state) noexcept -> float
{
    const auto part = [](float value) noexcept {
        if (!(value >= 0x1p-15f)) return std::uint32_t{0};
        auto bits = std::uint32_t{};
        value = value < 65504.0f ? value : 65504.0f;
        std::memcpy(&bits, &value, sizeof bits);
        return (bits + 0x1000u - 0x38000000u) >> 13;
    };
    const auto word = 0x40000000u | part(state.density) << 15 | part(state.temperature);
    auto cell = 0.0f;
    std::memcpy(&cell, &word, sizeof cell);
    return cell;
}
inline auto unpackFluidCell(float cell) noexcept -> FluidCellState
{
    const auto part = [](std::uint32_t bits) noexcept {
        auto value = 0.0f;
        const auto word = (bits << 13) + 0x38000000u;
        if (bits != 0) std::memcpy(&value, &word, sizeof value);
        return value;
    };
    auto word = std::uint32_t{};
    std::memcpy(&word, &cell, sizeof word);
    return {part(word >> 15 & 0x7fffu), part(word & 0x7fffu)};
}

// Who reads a tagged fluid (SpawnableHost::fluidFieldSourceReaders): the CPU needs its grid read back, a GPU reader gets a
// copy of it on the GPU (LbWorldFieldPack.h).
inline constexpr std::uint32_t kLbFluidReadByCpu = 1, kLbFluidReadByGpu = 2;

// A Flow Map (model 4) stands still: once its grid was made for each of its readers, it has nothing more to do. The engine keeps
// `served` and sets it after a step whose texture was whole (a streamed one may come in later: fluid2DWaitsForMap). Before it asks, it takes the
// readers out that went away, because the host forgets a grid that nobody reads, and the CPU when a read-back was lost.
inline void updateFluidServed(std::uint32_t readers, bool lost, std::uint32_t& served) noexcept
{
    served &= lost ? readers & ~kLbFluidReadByCpu : readers;
}
inline auto fluid2DStandsStill(const Fluid2DSettings& settings, std::uint32_t readers, std::uint32_t served) noexcept -> bool
{
    return settings.model == 4 && (readers & ~served) == 0;
}

// The largest coarse grids. That of the CPU is read back and handed over each frame, so it is small. That of the GPU is
// only copied there: 64 x 64 x 64 cells of a Fluid 3D, 256 x 256 of a Fluid 2D. The kernels FieldGrid and FieldGridGpu
// have the same numbers (Fluid2D.lsl, Fluid3D.lsl), and the editor has those of the CPU (GpuFluidField.cs); a test compares them.
struct FluidFieldLimit { std::uint32_t axisCells, cells; };
inline constexpr FluidFieldLimit kLbFluidFieldCpuLimit{64, 32768}, kLbFluidFieldGpuLimit{256, 262144};

// The smallest factor f that keeps the grid within the limit
// (the shaders' LiberaFluid3DFieldFactor / LiberaFluidFieldFactor). depth 1 for Fluid 2D.
inline auto fluidFieldFactor(std::uint32_t width, std::uint32_t height, std::uint32_t depth, const FluidFieldLimit& limit) noexcept
    -> std::uint32_t
{
    for (auto f = 1u; f < 1024u; ++f)
    {
        const auto x = (width + f - 1) / f, y = (height + f - 1) / f, z = (depth + f - 1) / f;
        if (x <= limit.axisCells && y <= limit.axisCells && z <= limit.axisCells && x * y * z <= limit.cells)
            return f;
    }
    return 1024u;
}

// Fluid 3D: the domain spans [0, size] (cell centres at (i + 0.5) * cell); the coarse box covers
// whole coarse cells, so it reaches past the domain when an axis is not a multiple of f.
inline auto kLbFluid3DFieldGrid(const Fluid3DSettings& settings, const FluidFieldLimit& limit = kLbFluidFieldCpuLimit) noexcept -> FluidFieldGrid
{
    auto grid = FluidFieldGrid{};
    const std::uint32_t n[3] = {settings.width, settings.height, settings.depth};
    const double size[3] = {settings.domainWidth, settings.domainHeight, settings.domainDepth};
    grid.factor = fluidFieldFactor(n[0], n[1], n[2], limit);
    for (auto k = 0; k < 3; ++k)
    {
        grid.dims[k] = (n[k] + grid.factor - 1) / grid.factor;
        grid.boxMin[k] = 0;
        grid.boxSize[k] = size[k] / n[k] * grid.factor * grid.dims[k];
    }
    return grid;
}

// Fluid 2D: the domain is centred on its origin in its xy plane; the grid is one cell thick, centred on that plane. That cell
// is as thick as fieldDepth says, or has no end that a reader could reach.
inline constexpr double kLbFluid2DAnyDepth = 1e7;
inline auto kLbFluid2DFieldGrid(const Fluid2DSettings& settings, const FluidFieldLimit& limit = kLbFluidFieldCpuLimit) noexcept -> FluidFieldGrid
{
    auto grid = FluidFieldGrid{};
    const std::uint32_t n[2] = {settings.width, settings.height};
    const double size[2] = {settings.domainWidth, settings.domainHeight};
    grid.factor = fluidFieldFactor(n[0], n[1], 1, limit);
    for (auto k = 0; k < 2; ++k)
    {
        grid.dims[k] = (n[k] + grid.factor - 1) / grid.factor;
        grid.boxMin[k] = -size[k] / 2;
        grid.boxSize[k] = size[k] / n[k] * grid.factor * grid.dims[k];
    }
    grid.boxSize[2] = settings.fieldDepth > 0 ? settings.fieldDepth : kLbFluid2DAnyDepth;
    grid.boxMin[2] = -grid.boxSize[2] / 2;
    return grid;
}

// The FieldGrid passes: velocity and state (dye) in, the coarse grid out into the Divergence scratch. When the CPU and the
// GPU both read the fluid, the grid of the CPU is made and its read-back recorded first, then that of the GPU over it.
inline constexpr Fluid3DDispatch kLbFluid3DFieldGridDispatch = {Fluid3DPass::FieldGrid, Fluid3DField::Velocity, Fluid3DField::State,
    Fluid3DField::Divergence, Fluid3DField::None};
inline constexpr Fluid3DDispatch kLbFluid3DFieldGridGpuDispatch = {Fluid3DPass::FieldGridGpu, Fluid3DField::Velocity, Fluid3DField::State,
    Fluid3DField::Divergence, Fluid3DField::None};
inline constexpr Fluid2DDispatch kLbFluid2DFieldGridDispatch = {Fluid2DPass::FieldGrid, Fluid2DField::Velocity, Fluid2DField::Dye,
    Fluid2DField::Divergence, Fluid2DField::None};
inline constexpr Fluid2DDispatch kLbFluid2DFieldGridGpuDispatch = {Fluid2DPass::FieldGridGpu, Fluid2DField::Velocity, Fluid2DField::Dye,
    Fluid2DField::Divergence, Fluid2DField::None};

} // namespace liberafx::gpu
