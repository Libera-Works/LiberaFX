// The grids of tagged fluids on the GPU, for the engines (#455, docs/design/fluid-fields.md). A tagged Fluid 2D / 3D that a
// GPU reader takes keeps its coarse grid on the GPU (its FieldGrid kernel writes it into the Divergence scratch after the
// steps of the frame), and each reader copies it into its own World Field buffer. One table for the whole engine, because a
// reader may play in another effect. Used on the thread that records GPU work, so no locks.
//
// Readers of the fluid's own effect take the grid of this frame: an effect steps its fluids first, each one after those that
// push it. Every other reader (an effect that may play before the fluid or after it, a fluid that pushes itself, also through
// others) takes the grid of the frame before, whatever the order is; for these the fluid keeps a second grid, from the first
// time that one of them comes too late to see it in the scratch.
#pragma once

#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace liberafx::gpu {

// Buffer: the engine's handle of a GPU buffer; a default one is none.
template <typename Buffer>
class FluidGridShare final
{
public:
    struct Grid final
    {
        Buffer cells{};
        std::array<double, 16> domainToEffect{}; // row-major, as the grid was made
        bool made = false;
    };

    // Before a fluid steps, which overwrites its scratch: copy(source, target) copies the grid that a late reader will need
    // (target: the buffer of an earlier call, or none yet) and says whether it could.
    template <typename Copy>
    void beginStep(std::uint32_t id, Copy copy)
    {
        const auto found = entries_.find(id);
        if (found == entries_.end()) return;
        auto &entry = found->second;
        entry.before.made = entry.now.made && entry.keep && copy(entry.now.cells, entry.before.cells);
        entry.before.domainToEffect = entry.now.domainToEffect;
        entry.now.made = false;
    }

    // After FieldGrid wrote the grid of this frame into `cells`.
    void made(std::uint32_t id, const Buffer &cells, const FluidFieldGrid &grid, const std::array<double, 16> &domainToEffect,
        std::uint64_t frame)
    {
        if (id == 0) return;
        auto &entry = entries_[id];
        entry.now = {cells, domainToEffect, true};
        entry.grid = grid;
        entry.frame = frame;
    }

    // The fluid is gone. Returns the buffer of its second grid, for engines that free buffers themselves.
    auto remove(std::uint32_t id) -> Buffer
    {
        const auto found = entries_.find(id);
        if (found == entries_.end()) return Buffer{};
        auto buffer = found->second.before.cells;
        entries_.erase(found);
        return buffer;
    }

    // Before a reader's words go to the GPU: writes the header of every grid that is there, and calls
    // copy(cells, first word in the reader's buffer, cell count) for it; the others stand still. late: the reader is a fluid in a
    // loop (settings inLoop).
    template <typename Copy>
    void place(std::uint32_t *words, std::size_t count, std::uint64_t frame, bool late, Copy copy)
    {
        const auto grids = world_field_pack::fluidGridCount(words, count);
        for (auto index = 0u; index < grids; ++index)
        {
            auto read = world_field_pack::FluidGridRead{};
            if (!world_field_pack::fluidGrid(words, count, index, read)) return;
            const auto found = entries_.find(read.grid);
            if (found == entries_.end()) continue;
            auto &entry = found->second;
            const auto tooLate = (late || read.otherEffect) && entry.now.made && entry.frame == frame;
            entry.keep = entry.keep || tooLate;
            const auto &grid = tooLate ? entry.before : entry.now;
            if (!grid.made || !world_field_pack::placeFluidGrid(words, count, index, grid.domainToEffect.data(), entry.grid.boxMin,
                    entry.grid.boxSize, entry.grid.dims))
                continue;
            copy(grid.cells, read.cells, read.cellCount);
        }
    }

private:
    struct Entry final
    {
        Grid now, before;
        FluidFieldGrid grid{};
        std::uint64_t frame = 0;
        bool keep = false;
    };
    std::unordered_map<std::uint32_t, Entry> entries_;
};

} // namespace liberafx::gpu
