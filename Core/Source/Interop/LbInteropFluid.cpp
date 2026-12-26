// #139 Fluid 2D / 3D through the C ABI (liberafx/Fields.h).
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"
#include "liberafx/engine/Fields/LbFluidReadback.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"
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
static_assert(offsetof(LiberaFluid3DSettings, version) == 4);
static_assert(sizeof(LiberaFluid3DSettings) == sizeof(gpu::Fluid3DSettings) + 4);
static_assert(offsetof(LiberaFluid3DSettings, sourceEnabled) - 4 == offsetof(gpu::Fluid3DSettings, sourceEnabled));
static_assert(offsetof(LiberaFluid3DSettings, exposureCompensation) - 4 == offsetof(gpu::Fluid3DSettings, exposureCompensation));
static_assert(offsetof(LiberaFluid3DSettings, forces) - 4 == offsetof(gpu::Fluid3DSettings, forces));
static_assert(offsetof(LiberaFluid3DSettings, pushedBy) - 4 == offsetof(gpu::Fluid3DSettings, pushedBy));
static_assert(offsetof(LiberaFluid3DSettings, light) - 4 == offsetof(gpu::Fluid3DSettings, light));
static_assert(sizeof(LiberaFluid3DLight) == sizeof(gpu::Fluid3DLight));
static_assert(offsetof(LiberaFluid3DLight, through) == offsetof(gpu::Fluid3DLight, through));
static_assert(sizeof(LiberaFluid3DSceneLight) == sizeof(gpu::Fluid3DSceneLight));
static_assert(offsetof(LiberaFluid3DLightPlan, version) == 4);
static_assert(sizeof(LiberaFluid3DLightPlan) == sizeof(gpu::Fluid3DLightPlan) + 4);
static_assert(offsetof(LiberaFluid3DLightPlan, draw) - 4 == offsetof(gpu::Fluid3DLightPlan, draw));
static_assert(sizeof(LiberaFluid2DUniforms) == sizeof(gpu::Fluid2DUniforms));
static_assert(offsetof(LiberaFluid2DUniforms, worldFieldWordCount) == offsetof(gpu::Fluid2DUniforms, worldFieldWordCount));
static_assert(sizeof(LiberaFluid3DConstants) == sizeof(gpu::Fluid3DConstants));
static_assert(sizeof(LiberaFluid3DNodes) == sizeof(gpu::Fluid3DNodes));
static_assert(sizeof(LiberaFluidDispatch) == sizeof(gpu::Fluid2DDispatch));
static_assert(sizeof(LiberaFluidDispatch) == sizeof(gpu::Fluid3DDispatch));
static_assert(LIBERA_FLUID3D_MAXIMUM_CELLS == gpu::kLbFluid3DMaximumCells);
static_assert(LIBERA_FLUID2D_PASS_FIELD_GRID == static_cast<int>(gpu::Fluid2DPass::FieldGrid));
static_assert(LIBERA_FLUID3D_PASS_FIELD_GRID == static_cast<int>(gpu::Fluid3DPass::FieldGrid));
static_assert(LIBERA_FLUID2D_PASS_FIELD_GRID_GPU == static_cast<int>(gpu::Fluid2DPass::FieldGridGpu));
static_assert(LIBERA_FLUID2D_PASS_FLOW_MAP == static_cast<int>(gpu::Fluid2DPass::FlowMap));
static_assert(LIBERA_FLUID3D_PASS_FIELD_GRID_GPU == static_cast<int>(gpu::Fluid3DPass::FieldGridGpu));
static_assert(LIBERA_FLUID2D_PASS_SHARPEN_WATER == static_cast<int>(gpu::Fluid2DPass::SharpenWater));
static_assert(LIBERA_FLUID3D_PASS_SHARPEN_WATER == static_cast<int>(gpu::Fluid3DPass::SharpenWater));

template <class Settings, class C>
auto read(const C* settings, Settings& out) -> bool
{
    if (!settings || settings->structSize < sizeof(C) || settings->sourceEnabled > 1 || settings->reserved0[0] ||
        settings->reserved0[1] || settings->reserved0[2])
        return false;
    std::memcpy(static_cast<void*>(&out), &settings->version, sizeof(Settings));
    return true;
}

template <class Plan>
auto copyPlan(const Plan& plan, LiberaFluidDispatch* passes, uint32_t capacity, uint32_t* outCount) -> LiberaResult
{
    *outCount = plan.count;
    if (capacity < plan.count || (plan.count && !passes)) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(passes, plan.passes.data(), plan.count * sizeof(LiberaFluidDispatch));
    return LIBERA_OK;
}

void writeFrame(const gpu::Fluid2DFrame& frame, LiberaFluidFrame& out)
{
    auto full = LiberaFluidFrame{};
    full.structSize = sizeof(full);
    full.substeps = frame.substeps;
    full.stepDelta = frame.stepDelta;
    full.discardedDelta = frame.discardedDelta;
    out = full;
}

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

struct LiberaFluidReadback final {
    explicit LiberaFluidReadback(uint32_t count) : cells(count), readback(count) {}
    uint32_t cells;
    gpu::FluidReadback readback;
};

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

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_plan(const LiberaFluid2DSettings* settings,
    LiberaFluidDispatch* passes, uint32_t capacity, uint32_t* outCount)
{
    auto s = gpu::Fluid2DSettings{};
    auto plan = gpu::Fluid2DPlan{};
    if (!outCount || !read(settings, s) || !gpu::makeFluid2DPlan(s, plan)) return LIBERA_INVALID_ARGUMENT;
    return copyPlan(plan, passes, capacity, outCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_maximum_step(const LiberaFluid2DSettings* settings, double* outStep)
{
    auto s = gpu::Fluid2DSettings{};
    if (!outStep || !read(settings, s) || !gpu::validFluid2DSettings(s)) return LIBERA_INVALID_ARGUMENT;
    *outStep = gpu::maximumStableFluid2DStep(s);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_frame(const LiberaFluid2DSettings* settings, double delta,
    LiberaFluidFrame* outFrame)
{
    auto s = gpu::Fluid2DSettings{};
    auto frame = gpu::Fluid2DFrame{};
    if (!outFrame || outFrame->structSize < sizeof(LiberaFluidFrame) || !read(settings, s) ||
        !gpu::makeFluid2DFrame(s, delta, frame))
        return LIBERA_INVALID_ARGUMENT;
    writeFrame(frame, *outFrame);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_uniforms(const LiberaFluid2DSettings* settings, float stepDelta,
    double time, LiberaFluid2DUniforms* outUniforms)
{
    auto s = gpu::Fluid2DSettings{};
    if (!outUniforms || !read(settings, s) || !gpu::validFluid2DSettings(s) || !std::isfinite(stepDelta) ||
        !std::isfinite(time))
        return LIBERA_INVALID_ARGUMENT;
    const auto uniforms = gpu::makeFluid2DUniforms(s, stepDelta, time);
    std::memcpy(outUniforms, &uniforms, sizeof(uniforms));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_set_domain_to_effect(LiberaFluid2DUniforms* uniforms,
    const double domainToEffect[16])
{
    if (!uniforms || !domainToEffect) return LIBERA_INVALID_ARGUMENT;
    auto value = gpu::Fluid2DUniforms{};
    std::memcpy(&value, uniforms, sizeof(value));
    double matrix[16];
    std::memcpy(matrix, domainToEffect, sizeof(matrix));
    const auto ok = gpu::setFluid2DDomainToEffect(value, matrix);
    std::memcpy(uniforms, &value, sizeof(value));
    return ok ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

// ---- Fluid 3D ----

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_validate(const LiberaFluid3DSettings* settings)
{
    auto s = gpu::Fluid3DSettings{};
    return read(settings, s) && gpu::validFluid3DSettings(s) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_plan(const LiberaFluid3DSettings* settings,
    LiberaFluidDispatch* passes, uint32_t capacity, uint32_t* outCount)
{
    auto s = gpu::Fluid3DSettings{};
    auto plan = gpu::Fluid3DPlan{};
    if (!outCount || !read(settings, s) || !gpu::makeFluid3DPlan(s, plan)) return LIBERA_INVALID_ARGUMENT;
    return copyPlan(plan, passes, capacity, outCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_maximum_step(const LiberaFluid3DSettings* settings, double* outStep)
{
    auto s = gpu::Fluid3DSettings{};
    if (!outStep || !read(settings, s) || !gpu::validFluid3DSettings(s)) return LIBERA_INVALID_ARGUMENT;
    *outStep = gpu::maximumStableFluid3DStep(s);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_frame(const LiberaFluid3DSettings* settings, double delta,
    LiberaFluidFrame* outFrame)
{
    auto s = gpu::Fluid3DSettings{};
    auto frame = gpu::Fluid3DFrame{};
    if (!outFrame || outFrame->structSize < sizeof(LiberaFluidFrame) || !read(settings, s) ||
        !gpu::makeFluid3DFrame(s, delta, frame))
        return LIBERA_INVALID_ARGUMENT;
    writeFrame({frame.substeps, frame.stepDelta, frame.discardedDelta}, *outFrame);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_constants(const LiberaFluid3DSettings* settings, float stepDelta,
    double time, LiberaFluid3DConstants* outConstants)
{
    auto s = gpu::Fluid3DSettings{};
    if (!outConstants || !read(settings, s) || !gpu::validFluid3DSettings(s) || !std::isfinite(stepDelta) ||
        !std::isfinite(time))
        return LIBERA_INVALID_ARGUMENT;
    const auto constants = gpu::makeFluid3DConstants(s, stepDelta, time);
    std::memcpy(outConstants, &constants, sizeof(constants));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_events(const LiberaFluid3DSettings* settings, uint32_t set, float amount,
    float fromSpeed, const float domainToEffect[16], double seconds, uint32_t instanceSeed, uint32_t step,
    LiberaFluid3DEventConstants* outConstants, uint32_t outBlocks[3])
{
    auto s = gpu::Fluid3DSettings{};
    if (!domainToEffect || !outConstants || !outBlocks || !read(settings, s)) return LIBERA_INVALID_ARGUMENT;
    auto matrix = std::array<float, 16>{};
    std::copy_n(domainToEffect, matrix.size(), matrix.begin());
    auto constants = gpu::Fluid3DEventConstants{};
    if (!gpu::makeFluid3DEvents(s, {set, amount, fromSpeed}, matrix, seconds, instanceSeed, step, constants)) return LIBERA_INVALID_ARGUMENT;
    static_assert(sizeof(*outConstants) == sizeof(constants));
    std::memcpy(outConstants, &constants, sizeof(constants));
    const auto blocks = gpu::fluid3DEventBlocks(s);
    std::copy(blocks.begin(), blocks.end(), outBlocks);
    return LIBERA_OK;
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
    const LiberaFluid3DSceneLight* scene, const double boxToWorld[16], LiberaFluid3DLightPlan* plan)
{
    auto s = gpu::Fluid3DSettings{};
    if (!scene || !boxToWorld || !plan || plan->structSize < sizeof(LiberaFluid3DLightPlan) || !read(settings, s) || !gpu::validFluid3DSettings(s))
        return LIBERA_INVALID_ARGUMENT;
    auto from = gpu::Fluid3DSceneLight{};
    std::memcpy(&from, scene, sizeof(from));
    auto kept = gpu::Fluid3DLightPlan{};
    std::memcpy(&kept, &plan->version, sizeof(kept));
    if (!gpu::updateFluid3DLight(s, from, boxToWorld, kept) && gpu::fluid3DLit(s)) return LIBERA_INVALID_ARGUMENT;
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

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_create(uint32_t cells, LiberaFluidReadbackHandle* outReadback)
{
    if (!outReadback) return LIBERA_INVALID_ARGUMENT;
    *outReadback = nullptr;
    if (cells == 0) return LIBERA_INVALID_ARGUMENT;
    *outReadback = new (std::nothrow) LiberaFluidReadback(cells);
    return *outReadback ? LIBERA_OK : LIBERA_OUT_OF_MEMORY;
}

void LIBERA_INTEROP_CALL libera_fluid_readback_destroy(LiberaFluidReadbackHandle readback)
{
    delete readback;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_begin(LiberaFluidReadbackHandle readback, uint32_t readers,
    const double* domainToEffect, int32_t* slot)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    if (!domainToEffect || !slot) return LIBERA_INVALID_ARGUMENT;
    auto matrix = std::array<double, 16>{};
    std::copy_n(domainToEffect, matrix.size(), matrix.begin());
    *slot = readback->readback.begin(readers, matrix);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_arrived(LiberaFluidReadbackHandle readback, int32_t slot, const float* values,
    uint32_t count)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    try {
        readback->readback.arrived(slot, values, count);
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_forget(LiberaFluidReadbackHandle readback)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    readback->readback.forget();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_consume(LiberaFluidReadbackHandle readback, float* cells, uint32_t count,
    double* domainToEffect, uint32_t* fresh)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    if (!cells || count < readback->cells || !domainToEffect || !fresh) return LIBERA_INVALID_ARGUMENT;
    try {
        auto newest = std::vector<float>{};
        auto matrix = std::array<double, 16>{};
        auto latency = 0;
        *fresh = readback->readback.consume(newest, matrix, latency) ? 1u : 0u;
        std::copy(newest.begin(), newest.end(), cells);
        if (*fresh != 0) std::copy(matrix.begin(), matrix.end(), domainToEffect);
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_take_lost(LiberaFluidReadbackHandle readback, uint32_t* lost)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    if (!lost) return LIBERA_INVALID_ARGUMENT;
    *lost = readback->readback.takeLost() ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_counts(LiberaFluidReadbackHandle readback, uint32_t* deliveries, float* fastest)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    if (!deliveries || !fastest) return LIBERA_INVALID_ARGUMENT;
    const auto counts = readback->readback.counts();
    *deliveries = counts.deliveries;
    *fastest = counts.fastest;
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
