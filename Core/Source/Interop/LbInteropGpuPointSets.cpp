#include "LbInteropInternal.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <cstring>
#include <new>
#include <vector>

using namespace liberafx::interop_detail;

// Defined with the CPU particle interop (LbInteropCpuParticles.cpp): a zero container and instance 0 select the root.
auto readCpuParticleScope(const uint8_t containerId[16], uint64_t instanceId, liberafx::SpawnableScope& out) -> bool;

// #140 GPU particles and GPU topologies as Point Set sources (docs/design/gpu-point-set-sources.md).
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_point_set_read_back(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, uint32_t* wanted)
{
    if (!wanted) return LIBERA_INVALID_ARGUMENT;
    *wanted = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto value = false;
        const auto result = findSpawnableHost(host)->gpuPointSetReadBack(scope, set, value);
        if (result == liberafx::Result::InvalidHandle) return LIBERA_OK; // no CPU world: nobody reads it
        *wanted = value ? 1u : 0u;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_point_set(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, const uint32_t* words,
    uint64_t count)
{
    auto scope = liberafx::SpawnableScope{};
    if (!words || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setGpuPointSet(scope, set, words, count));
    });
}

namespace lb_interop_gpu_point_sets_detail {
auto copyRegion(const std::vector<uint32_t>& region, uint32_t* out, uint64_t capacity, uint64_t* words) -> LiberaResult
{
    *words = region.size();
    if (!out) return LIBERA_OK;
    if (capacity < region.size()) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(out, region.data(), region.size() * sizeof(uint32_t));
    return LIBERA_OK;
}
} // namespace lb_interop_gpu_point_sets_detail

LiberaResult LIBERA_INTEROP_CALL libera_gpu_point_set_reference_particles(
    const void* particles, uint32_t slots, uint32_t points, uint32_t events, uint32_t* out, uint64_t capacity, uint64_t* words)
{
    namespace gps = liberafx::gpu_point_set;
    if (!words || (!particles && slots) || points > gps::kLbMaxPoints || gps::eventKinds(events) > gps::kLbEventLinks) return LIBERA_INVALID_ARGUMENT;
    try {
        std::vector<gps::Particle> copy(slots);
        if (slots) std::memcpy(copy.data(), particles, sizeof(gps::Particle) * slots);
        std::vector<uint32_t> region;
        gps::publishParticles(copy.data(), slots, points, region, events);
        return lb_interop_gpu_point_sets_detail::copyRegion(region, out, capacity, words);
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_point_set_reference_topology(
    const float* points, uint32_t built, uint32_t pointCapacity, const uint32_t* segments, uint32_t segmentCount,
    uint32_t pointLimit, uint32_t primitiveLimit, uint32_t* out, uint64_t capacity, uint64_t* words)
{
    namespace gps = liberafx::gpu_point_set;
    if (!words || (!points && pointCapacity) || (!segments && segmentCount) || pointLimit > gps::kLbMaxPoints ||
        primitiveLimit > gps::kLbMaxPrimitives || segmentCount > pointCapacity)
        return LIBERA_INVALID_ARGUMENT;
    try {
        std::vector<gps::TopologyPoint> copy(pointCapacity);
        if (pointCapacity) std::memcpy(copy.data(), points, sizeof(gps::TopologyPoint) * pointCapacity);
        std::vector<uint32_t> region;
        gps::publishTopology(copy.data(), built, segments, segmentCount, pointCapacity, pointLimit, primitiveLimit, region);
        return lb_interop_gpu_point_sets_detail::copyRegion(region, out, capacity, words);
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}
