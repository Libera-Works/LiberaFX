// #139 Fluid 2D / 3D through the C ABI (liberafx/Fields.h).
#include "LbInteropFluidSettings.h"
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"
#include "liberafx/engine/Host/LbEffectMemory.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <new>

namespace interop_fluid_detail {

namespace gpu = liberafx::gpu;

// The C settings are structSize, then the Core settings byte for byte.
static_assert(offsetof(LiberaFluid2DSettings, version) == 4);
static_assert(sizeof(LiberaFluid2DSettings) == sizeof(gpu::Fluid2DSettings) + 4);
static_assert(offsetof(LiberaFluid2DSettings, sourceEnabled) - 4 == offsetof(gpu::Fluid2DSettings, sourceEnabled));
static_assert(offsetof(LiberaFluid2DSettings, forces) - 4 == offsetof(gpu::Fluid2DSettings, forces));
static_assert(offsetof(LiberaFluid2DSettings, pushedBy) - 4 == offsetof(gpu::Fluid2DSettings, pushedBy));
static_assert(offsetof(LiberaFluid2DSettings, colorA) - 4 == offsetof(gpu::Fluid2DSettings, colorA));
static_assert(offsetof(LiberaFluid2DSettings, exposureCompensation) - 4 == offsetof(gpu::Fluid2DSettings, exposureCompensation));
static_assert(offsetof(LiberaFluid2DSettings, fieldDepth) - 4 == offsetof(gpu::Fluid2DSettings, fieldDepth));
static_assert(offsetof(LiberaFluid2DSettings, sourceRing) - 4 == offsetof(gpu::Fluid2DSettings, sourceRing));
static_assert(offsetof(LiberaFluid2DSettings, drainStrength) - 4 == offsetof(gpu::Fluid2DSettings, drainStrength));
static_assert(offsetof(LiberaFluid2DSettings, instanceSeed) - 4 == offsetof(gpu::Fluid2DSettings, instanceSeed));
static_assert(sizeof(LiberaFluid2DForceNode) == sizeof(gpu::Fluid2DForceNode) && offsetof(LiberaFluid2DForceNode, eachPlay) == offsetof(gpu::Fluid2DForceNode, eachPlay));
static_assert(offsetof(LiberaFluid3DSettings, version) == 4);
static_assert(sizeof(LiberaFluid3DSettings) == sizeof(gpu::Fluid3DSettings) + 4);
static_assert(offsetof(LiberaFluid3DSettings, sourceEnabled) - 4 == offsetof(gpu::Fluid3DSettings, sourceEnabled));
static_assert(offsetof(LiberaFluid3DSettings, exposureCompensation) - 4 == offsetof(gpu::Fluid3DSettings, exposureCompensation));
static_assert(offsetof(LiberaFluid3DSettings, forces) - 4 == offsetof(gpu::Fluid3DSettings, forces));
static_assert(offsetof(LiberaFluid3DSettings, pushedBy) - 4 == offsetof(gpu::Fluid3DSettings, pushedBy));
static_assert(offsetof(LiberaFluid3DSettings, light) - 4 == offsetof(gpu::Fluid3DSettings, light));
static_assert(offsetof(LiberaFluid3DSettings, filledBy) - 4 == offsetof(gpu::Fluid3DSettings, filledBy));
static_assert(offsetof(LiberaFluid3DSettings, still) - 4 == offsetof(gpu::Fluid3DSettings, still));
static_assert(offsetof(LiberaFluid3DSettings, instanceSeed) - 4 == offsetof(gpu::Fluid3DSettings, instanceSeed));
static_assert(sizeof(LiberaFluid3DForceNode) == sizeof(gpu::Fluid3DForceNode) && offsetof(LiberaFluid3DForceNode, eachPlay) == offsetof(gpu::Fluid3DForceNode, eachPlay));
static_assert(sizeof(LiberaFluid3DLight) == sizeof(gpu::Fluid3DLight));
static_assert(offsetof(LiberaFluid3DLight, through) == offsetof(gpu::Fluid3DLight, through));
static_assert(offsetof(LiberaFluid3DLight, effectLights) == offsetof(gpu::Fluid3DLight, effectLights));
static_assert(offsetof(LiberaFluid3DLightPlan, points) - 4 == offsetof(gpu::Fluid3DLightPlan, points));
static_assert(sizeof(LiberaSceneLight) == sizeof(liberafx::SceneLight));
static_assert(offsetof(LiberaFluid3DLightPlan, version) == 4);
static_assert(sizeof(LiberaFluid3DLightPlan) == sizeof(gpu::Fluid3DLightPlan) + 4);
static_assert(offsetof(LiberaFluid3DLightPlan, draw) - 4 == offsetof(gpu::Fluid3DLightPlan, draw));
static_assert(sizeof(LiberaFluid3DNodes) == sizeof(gpu::Fluid3DNodes));
static_assert(LIBERA_FLUID3D_MAXIMUM_CELLS == gpu::kLbFluid3DMaximumCells);

auto fieldLimit(std::uint32_t reader) noexcept -> const gpu::FluidFieldLimit*
{
    return reader == gpu::kLbFluidReadByCpu ? &gpu::kLbFluidFieldCpuLimit
        : reader == gpu::kLbFluidReadByGpu ? &gpu::kLbFluidFieldGpuLimit : nullptr;
}

void writeGrid(const gpu::FluidFieldGrid& grid, LiberaFluidFieldGrid& out)
{
    auto full = LiberaFluidFieldGrid{};
    full.structSize = sizeof(full);
    full.factor = grid.factor;
    for (auto axis = 0; axis < 3; ++axis) {
        full.dims[axis] = grid.dims[axis];
        full.boxMin[axis] = grid.boxMin[axis];
        full.boxSize[axis] = grid.boxSize[axis];
    }
    out = full;
}

auto toKey(const LiberaFluidGridKey* key, gpu::FluidGridKey& out) -> bool
{
    if (!key || key->kind > LIBERA_FLUID_GRID_3D || key->width == 0 || key->height == 0 || key->depth == 0 ||
        (key->kind == LIBERA_FLUID_GRID_2D && key->depth != 1))
        return false;
    out = {static_cast<gpu::FluidGridKind>(key->kind), key->width, key->height, key->depth};
    return true;
}

} // namespace interop_fluid_detail
using namespace interop_fluid_detail;

struct LiberaFluidGridPool final {
    gpu::FluidGridPool<uint64_t> pool;
    LiberaFluidGridAllocate allocate = nullptr;
    LiberaFluidGridDestroy destroy = nullptr;
    void* context = nullptr;

    auto allocator()
    {
        return [this](const gpu::FluidGridKey& key, uint64_t& grid) -> bool {
            const auto c = LiberaFluidGridKey{static_cast<uint32_t>(key.kind), key.width, key.height, key.depth};
            return allocate(context, &c, &grid) != 0;
        };
    }
    auto destroyer()
    {
        return [this](uint64_t&& grid) { destroy(context, grid); };
    }
};

extern "C" {

// ---- Fluid 2D ----

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_validate(const LiberaFluid2DSettings* settings)
{
    auto s = gpu::Fluid2DSettings{};
    return read(settings, s) && gpu::validFluid2DSettings(s) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

// ---- Fluid 3D ----

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_validate(const LiberaFluid3DSettings* settings)
{
    auto s = gpu::Fluid3DSettings{};
    return read(settings, s) && gpu::validFluid3DSettings(s) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_nodes(const LiberaFluid3DSettings* settings,
    LiberaFluid3DNodes* outNodes)
{
    auto s = gpu::Fluid3DSettings{};
    if (!outNodes || !read(settings, s) || !gpu::validFluid3DSettings(s)) return LIBERA_INVALID_ARGUMENT;
    const auto nodes = gpu::makeFluid3DNodes(s);
    std::memcpy(outNodes, nodes.data(), sizeof(nodes));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_light(const LiberaFluid3DSettings* settings,
    const LiberaSceneLight* scene, const LiberaBoxLights* lights, const double boxToWorld[16], LiberaFluid3DLightPlan* plan)
{
    auto s = gpu::Fluid3DSettings{};
    if (!scene || !boxToWorld || !plan || plan->structSize < sizeof(LiberaFluid3DLightPlan) || !read(settings, s) || !gpu::validFluid3DSettings(s))
        return LIBERA_INVALID_ARGUMENT;
    auto from = liberafx::SceneLight{};
    std::memcpy(&from, scene, sizeof(from));
    auto reach = liberafx::draw::BoxLights{};
    if (lights) std::memcpy(&reach, lights, sizeof(reach));
    auto kept = gpu::Fluid3DLightPlan{};
    std::memcpy(&kept, &plan->version, sizeof(kept));
    if (!gpu::updateFluid3DLight(s, from, boxToWorld, kept, lights ? &reach : nullptr) && gpu::fluid3DLit(s)) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(&plan->version, &kept, sizeof(kept));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_draw(const LiberaFluid3DSettings* settings, const LiberaFluid3DDrawView* view,
    LiberaFluid3DDraw* outDraw)
{
    auto s = gpu::Fluid3DSettings{};
    if (!view || view->structSize < sizeof(LiberaFluid3DDrawView) || view->orthographic > 1 || !outDraw ||
        outDraw->structSize < sizeof(LiberaFluid3DDraw) || !read(settings, s) || !gpu::validFluid3DSettings(s))
        return LIBERA_INVALID_ARGUMENT;
    auto from = gpu::Fluid3DDrawView{};
    std::copy_n(view->domainToHost, 16, from.domainToHost.begin());
    std::copy_n(view->eye, 3, from.eye.begin());
    std::copy_n(view->forward, 3, from.forward.begin());
    std::copy_n(view->cells, 3, from.cells);
    from.orthographic = view->orthographic;
    auto constants = gpu::Fluid3DDrawConstants{};
    outDraw->visible = gpu::makeFluid3DDraw(s, from, constants) ? 1u : 0u;
    static_assert(sizeof(LiberaFluid3DDraw) - offsetof(LiberaFluid3DDraw, camera) == sizeof(constants));
    std::memcpy(outDraw->camera, &constants, sizeof(constants));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_refusal(const char* effect, uint32_t effectLength, uint64_t held, uint64_t wanted,
    char* text, uint32_t capacity, uint32_t* bytes)
{
    if (!bytes || (!effect && effectLength != 0) || (!text && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
    *bytes = 0;
    if (capacity != 0) text[0] = '\0';
    if (liberafx::fitsEffectMemory(held, wanted)) return LIBERA_OK;
    try
    {
        const auto message = liberafx::effectMemoryRefusal({effect ? effect : "", effectLength}, held, wanted);
        *bytes = static_cast<uint32_t>(message.size());
        if (capacity == 0) return LIBERA_OK;
        const auto count = std::min<std::size_t>(message.size(), capacity - 1);
        std::memcpy(text, message.data(), count);
        text[count] = '\0';
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

// ---- Fluid Field ----

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_field_grid(const LiberaFluid2DSettings* settings,
    uint32_t reader, LiberaFluidFieldGrid* outGrid)
{
    auto s = gpu::Fluid2DSettings{};
    const auto* limit = fieldLimit(reader);
    if (!limit || !outGrid || outGrid->structSize < sizeof(LiberaFluidFieldGrid) || !read(settings, s) ||
        !gpu::validFluid2DSettings(s))
        return LIBERA_INVALID_ARGUMENT;
    writeGrid(gpu::kLbFluid2DFieldGrid(s, *limit), *outGrid);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_field_grid(const LiberaFluid3DSettings* settings,
    uint32_t reader, LiberaFluidFieldGrid* outGrid)
{
    auto s = gpu::Fluid3DSettings{};
    const auto* limit = fieldLimit(reader);
    if (!limit || !outGrid || outGrid->structSize < sizeof(LiberaFluidFieldGrid) || !read(settings, s) ||
        !gpu::validFluid3DSettings(s))
        return LIBERA_INVALID_ARGUMENT;
    writeGrid(gpu::kLbFluid3DFieldGrid(s, *limit), *outGrid);
    return LIBERA_OK;
}

// ---- Grid pool ----

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_bytes(const LiberaFluidGridKey* key, uint64_t* outBytes)
{
    auto native = gpu::FluidGridKey{};
    if (!outBytes || !toKey(key, native)) return LIBERA_INVALID_ARGUMENT;
    *outBytes = gpu::fluidGridBytes(native);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_create(LiberaFluidGridAllocate allocate,
    LiberaFluidGridDestroy destroy, void* context, LiberaFluidGridPoolHandle* outPool)
{
    if (!outPool) return LIBERA_INVALID_ARGUMENT;
    *outPool = nullptr;
    if (!allocate || !destroy) return LIBERA_INVALID_ARGUMENT;
    auto* pool = new (std::nothrow) LiberaFluidGridPool{};
    if (!pool) return LIBERA_OUT_OF_MEMORY;
    pool->allocate = allocate;
    pool->destroy = destroy;
    pool->context = context;
    *outPool = pool;
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_fluid_grid_pool_destroy(LiberaFluidGridPoolHandle pool)
{
    if (!pool) return;
    pool->pool.trim(pool->destroyer());
    delete pool;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_set_limits(LiberaFluidGridPoolHandle pool, uint64_t capacity,
    uint64_t idleLimit)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    pool->pool.setCapacity(capacity, pool->destroyer());
    pool->pool.setIdleLimit(idleLimit, pool->destroyer());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_acquire(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key, uint64_t* outGrid, uint32_t* outOutcome)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    auto native = gpu::FluidGridKey{};
    if (!outGrid || !outOutcome || !toKey(key, native)) return LIBERA_INVALID_ARGUMENT;
    try {
        auto grid = uint64_t{};
        const auto outcome = pool->pool.acquire(native, grid, pool->allocator(), pool->destroyer());
        *outOutcome = static_cast<uint32_t>(outcome);
        *outGrid = outcome == gpu::FluidGridAcquire::Reused || outcome == gpu::FluidGridAcquire::Allocated ? grid : 0;
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_release(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key, uint64_t grid)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    auto native = gpu::FluidGridKey{};
    if (!toKey(key, native)) return LIBERA_INVALID_ARGUMENT;
    try {
        pool->pool.release(native, grid, pool->destroyer());
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_forget(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    auto native = gpu::FluidGridKey{};
    if (!toKey(key, native)) return LIBERA_INVALID_ARGUMENT;
    pool->pool.forget(native);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_prewarm(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key, uint32_t count, uint32_t* outIdle)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    auto native = gpu::FluidGridKey{};
    if (!outIdle || !toKey(key, native)) return LIBERA_INVALID_ARGUMENT;
    try {
        *outIdle = pool->pool.prewarm(native, count, pool->allocator());
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_trim(LiberaFluidGridPoolHandle pool)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    pool->pool.trim(pool->destroyer());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_statistics(LiberaFluidGridPoolHandle pool,
    LiberaFluidGridPoolStatistics* outStatistics)
{
    if (!pool) return LIBERA_INVALID_HANDLE;
    if (!outStatistics || outStatistics->structSize < sizeof(LiberaFluidGridPoolStatistics))
        return LIBERA_INVALID_ARGUMENT;
    const auto& value = pool->pool.statistics();
    auto full = LiberaFluidGridPoolStatistics{};
    full.structSize = sizeof(full);
    full.live = value.live;
    full.idle = value.idle;
    full.allocations = value.allocations;
    full.reuses = value.reuses;
    full.drops = value.drops;
    full.evictions = value.evictions;
    full.liveBytes = value.liveBytes;
    full.idleBytes = value.idleBytes;
    *outStatistics = full;
    return LIBERA_OK;
}

} // extern "C"
