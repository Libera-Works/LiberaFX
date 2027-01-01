// Fluid grid pool and prewarm for Godot (#123, docs/design/fluid-prealloc.md).
//
// One process-wide liberafx::gpu::FluidGridPool of grid sets on the global RenderingDevice: a Fluid 2D set is
// its seven field buffers and the dye, field and colour textures; a Fluid 3D set is its eight field buffers
// (Published holds two vectors per cell). The fluid bridges acquire and release sets on the render thread;
// a reused set is cleared to zero. The script class LiberaFxFluidPool prewarms a package's grids (and the
// shared bridges' compute pipelines), trims idle sets and reads the counters.
#pragma once
#include "liberafx/engine/Fields/LbFluidGridPool.h"
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <cstdint>
#include <functional>
#include <vector>

namespace liberafx::godot_adapter::fluid_pool {

struct Grid final {
    std::vector<godot::RID> buffers;
    std::vector<godot::RID> textures;
};

using Allocate = std::function<bool(const liberafx::gpu::FluidGridKey&, Grid&)>;

// Render thread (inside a fluid bridge task).
auto acquire(const liberafx::gpu::FluidGridKey& key, Grid& grid, const Allocate& allocate) -> liberafx::gpu::FluidGridAcquire;
void release(const liberafx::gpu::FluidGridKey& key, Grid grid);
void forget(const liberafx::gpu::FluidGridKey& key);
auto prewarm(const liberafx::gpu::FluidGridKey& key, std::uint32_t count, const Allocate& allocate) -> std::uint32_t;

// Main thread. Capacity 0 = unlimited (the runtime profile's fluidMemoryMiB sets it).
void setCapacity(std::uint64_t bytes);
auto capacity() -> std::uint64_t;
void trim();
auto statistics() -> liberafx::gpu::FluidGridPoolStatistics;
// Extension uninitialize: idle sets and the shared fluid bridges.
void shutdown();

void registerClasses();

class LiberaFxFluidPool final : public godot::Object {
    GDCLASS(LiberaFxFluidPool, godot::Object)

public:
    // Allocates `copies` idle grid sets per Fluid 2D / Fluid 3D node of the package (root and templates) and
    // compiles the shared fluid pipelines. Returns the idle sets now ready for those nodes, or -1 on error.
    static int prewarm(const godot::PackedByteArray& packageBytes, int copies = 1);
    static void trim_pool();
    static godot::Dictionary statistics_dictionary();
    static void set_capacity_mib(int64_t mebibytes);

protected:
    static void _bind_methods();
};

} // namespace liberafx::godot_adapter::fluid_pool
