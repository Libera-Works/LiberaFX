#include "LbInteropGpuSources.h"
#include "LbInteropInternal.h"

#include <algorithm>
#include <cstring>
#include <limits>

using namespace liberafx::interop_detail;

// Particle Field (docs/design/field-kinds.md §10.6): GPU-gathered grids the engines read back.
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_particle_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t field, const uint32_t* dims, const uint32_t* cells)
{
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setParticleFieldSource(source, field, dims, cells));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_particle_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected)
{
    if (!collected) return LIBERA_INVALID_ARGUMENT;
    *collected = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *collected = findSpawnableHost(host)->particleFieldSourceCollected(source) ? 1u : 0u;
        return LIBERA_OK;
    });
}

// ---- Read-backs with a tag (liberafx/Readbacks.h) ----

// Defined with the CPU particle interop (LbInteropCpuParticles.cpp): a zero container and instance 0 select the root.
auto readCpuParticleScope(const uint8_t containerId[16], uint64_t instanceId, liberafx::SpawnableScope& out) -> bool;

struct LiberaReadback final
{
    std::shared_ptr<liberafx::gpu::Readback> readback;
};

namespace lb_interop_readbacks_detail
{
using liberafx::gpu::GpuSource;

template <typename Function>
auto checked(Function&& function) noexcept -> LiberaResult
{
    try { return function(); }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
    catch (...) { return LIBERA_INTERNAL_ERROR; }
}

template <typename T>
auto at(const std::vector<T>& list, std::uint32_t index) -> const T* { return index < list.size() ? &list[index] : nullptr; }

// Null: the payload has no such entry. node: the system or fluid it belongs to.
auto make(const LiberaGpuSourceInput& input, const std::shared_ptr<liberafx::gpu::Readbacks>& tags, const std::uint8_t*& node) -> std::shared_ptr<GpuSource>
{
    const auto& payload = gpuPayloadOf(input.payload);
    if (input.owner == LIBERA_GPU_SOURCE_OF_PROGRAM)
    {
        const auto* program = at(payload.programs, input.index);
        if (!program) return {};
        node = program->nodeId.data();
        if (input.kind == LIBERA_GPU_SOURCE_POINTS && program->fieldSource) return GpuSource::points(tags, *program->fieldSource);
        if (input.kind == LIBERA_GPU_SOURCE_PARTICLE_GRID)
            if (const auto* field = at(program->particleFields, input.entry)) return GpuSource::particleGrid(tags, *field);
        if (input.kind == LIBERA_GPU_SOURCE_POINT_SET)
            if (const auto* set = at(program->pointSetPublishes, input.entry)) return GpuSource::pointSet(tags, *set);
        return {};
    }
    if (input.owner == LIBERA_GPU_SOURCE_OF_FLUID2D)
    {
        const auto* fluid = at(payload.fluids2D, input.index);
        if (!fluid || input.kind != LIBERA_GPU_SOURCE_FLUID_GRID) return {};
        node = fluid->nodeId.data();
        return GpuSource::fluidGrid(tags, fluid->field);
    }
    const auto* fluid = input.owner == LIBERA_GPU_SOURCE_OF_FLUID3D ? at(payload.fluids3D, input.index) : nullptr;
    if (!fluid) return {};
    node = fluid->nodeId.data();
    if (input.kind == LIBERA_GPU_SOURCE_POINTS && fluid->fieldSource) return GpuSource::points(tags, *fluid->fieldSource);
    if (input.kind == LIBERA_GPU_SOURCE_FLUID_GRID) return GpuSource::fluidGrid(tags, fluid->field);
    if (input.kind == LIBERA_GPU_SOURCE_POINT_SET)
        if (const auto* events = at(fluid->surfaceEvents, input.entry)) return GpuSource::pointSet(tags, events->publish);
    return {};
}
} // namespace lb_interop_readbacks_detail
using namespace lb_interop_readbacks_detail;

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_give(LiberaEffectWorldHandle world, uint32_t tag, const void* bytes, uint64_t size)
{
    return checked([&]() -> LiberaResult
    {
        const auto tags = findReadbacks(world);
        if (!tags) return LIBERA_INVALID_HANDLE;
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(size, std::numeric_limits<std::size_t>::max()));
        return tags->give(tag, bytes, count) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_create(LiberaEffectWorldHandle world, LiberaSpawnableHostHandle host,
    const LiberaGpuSourceInput* input, LiberaGpuSourceHandle* outSource)
{
    if (!outSource) return LIBERA_INVALID_ARGUMENT;
    *outSource = nullptr;
    auto scope = liberafx::SpawnableScope{};
    if (!input || input->structSize != sizeof(LiberaGpuSourceInput) || !input->payload || input->reserved ||
        !readCpuParticleScope(input->containerId, input->instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        const auto tags = findReadbacks(world);
        if (!tags) return LIBERA_INVALID_HANDLE;
        const std::uint8_t* node = nullptr;
        auto made = std::make_unique<LiberaGpuSource>();
        made->source = make(*input, tags, node);
        if (!made->source) return LIBERA_INVALID_ARGUMENT;
        const auto result = findSpawnableHost(host)->addGpuSource(made->source, scope, node);
        if (result == liberafx::Result::Ok) *outSource = made.release();
        return toLiberaResult(result);
    });
}

void LIBERA_INTEROP_CALL libera_gpu_source_release(LiberaGpuSourceHandle source) { delete source; }

LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_place(LiberaGpuSourceHandle source, const double matrix[16])
{
    if (!source) return LIBERA_INVALID_HANDLE;
    return matrix && source->source->place(matrix) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_forget(LiberaGpuSourceHandle source)
{
    if (!source) return LIBERA_INVALID_HANDLE;
    source->source->forget();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_publish_gpu_sources(LiberaSpawnableHostHandle host)
{
    return guardedSpawnable(host, [&]() -> LiberaResult { return toLiberaResult(findSpawnableHost(host)->publishGpuSources()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_state(LiberaGpuSourceHandle source, LiberaGpuSourceState* outState)
{
    if (!source) return LIBERA_INVALID_HANDLE;
    if (!outState || outState->structSize != sizeof(LiberaGpuSourceState)) return LIBERA_INVALID_ARGUMENT;
    const auto counts = source->source->counts();
    *outState = {sizeof(LiberaGpuSourceState), source->source->readers(), source->source->gridId(), counts.deliveries, counts.pending};
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_take_lost(LiberaGpuSourceHandle source, uint32_t* outLost)
{
    if (!source) return LIBERA_INVALID_HANDLE;
    if (!outLost) return LIBERA_INVALID_ARGUMENT;
    *outLost = source->source->takeLost() ? 1u : 0u;
    return LIBERA_OK;
}

float LIBERA_INTEROP_CALL libera_gpu_source_fastest(LiberaGpuSourceHandle source)
{
    try { return source ? source->source->fastest() : 0.0f; }
    catch (...) { return 0.0f; }
}

LiberaResult LIBERA_INTEROP_CALL libera_readback_create(LiberaEffectWorldHandle world, uint64_t bytes, LiberaReadbackHandle* outReadback)
{
    if (!outReadback) return LIBERA_INVALID_ARGUMENT;
    *outReadback = nullptr;
    if (bytes == 0 || bytes > std::numeric_limits<std::uint32_t>::max()) return LIBERA_INVALID_ARGUMENT; // an entry of a list has 32 bits
    return checked([&]() -> LiberaResult
    {
        auto tags = findReadbacks(world);
        if (!tags) return LIBERA_INVALID_HANDLE;
        auto made = std::make_unique<LiberaReadback>();
        made->readback = liberafx::gpu::Readback::create(std::move(tags), static_cast<std::size_t>(bytes));
        *outReadback = made.release();
        return LIBERA_OK;
    });
}

void LIBERA_INTEROP_CALL libera_readback_release(LiberaReadbackHandle readback) { delete readback; }

LiberaResult LIBERA_INTEROP_CALL libera_readback_ask(LiberaReadbackHandle readback, uint32_t wanted, const double* stamp, uint32_t* outTag)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    if (!outTag || wanted > 1) return LIBERA_INVALID_ARGUMENT;
    *outTag = 0;
    return checked([&]() -> LiberaResult
    {
        auto with = liberafx::gpu::ReadbackStamp{};
        if (stamp) std::copy_n(stamp, with.size(), with.begin());
        *outTag = readback->readback->ask(wanted != 0, with);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_readback_forget(LiberaReadbackHandle readback)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    readback->readback->forget();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_readback_consume(LiberaReadbackHandle readback, void* bytes, uint64_t capacity, double stamp[16],
    uint32_t* outLatency, uint32_t* outFresh)
{
    if (!readback) return LIBERA_INVALID_HANDLE;
    const auto size = readback->readback->bytes();
    if (!bytes || capacity < size || !stamp || !outLatency || !outFresh) return LIBERA_INVALID_ARGUMENT;
    *outFresh = readback->readback->consume([&](const std::uint8_t* from, const liberafx::gpu::ReadbackStamp& with, std::uint32_t latency)
    {
        std::memcpy(bytes, from, size);
        std::copy(with.begin(), with.end(), stamp);
        *outLatency = latency;
    }) ? 1u : 0u;
    return LIBERA_OK;
}
