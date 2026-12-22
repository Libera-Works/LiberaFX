#include "../Interop/LbInteropInternal.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include <algorithm>
#include <vector>

using namespace liberafx::interop_detail;

auto readCpuParticleScope(const uint8_t containerId[16], uint64_t instanceId,
                          liberafx::SpawnableScope& out) -> bool
{
    if (!containerId)
    {
        return false;
    }
    auto anyContainerByte = false;
    for (auto index = 0u; index < 16; ++index)
    {
        anyContainerByte = anyContainerByte || containerId[index] != 0;
    }
    if (!instanceId && !anyContainerByte)
    {
        out = {};
        return true;
    }
    if (!instanceId || !anyContainerByte)
    {
        return false;
    }
    out = {};
    out.kind = liberafx::SpawnableScopeKind::Instance;
    std::memcpy(out.containerId, containerId, 16);
    out.instanceId = instanceId;
    return true;
}

namespace interop_cpu_particles_detail {
struct JournalBuffer final {
    void* data;
    std::size_t bytes;
};

auto journalBuffersValid(const std::array<JournalBuffer, 4>& buffers) noexcept -> bool
{
    for (auto index = std::size_t{}; index < buffers.size(); ++index)
    {
        const auto address = reinterpret_cast<std::uintptr_t>(buffers[index].data);
        const auto bytes = buffers[index].bytes;
        if (!bytes)
        {
            continue;
        }
        if (!buffers[index].data || address % 8 ||
            bytes > std::numeric_limits<std::uintptr_t>::max() - address)
        {
            return false;
        }
        for (auto other = std::size_t{}; other < index; ++other)
        {
            const auto otherBytes = buffers[other].bytes;
            if (!otherBytes)
            {
                continue;
            }
            const auto otherAddress = reinterpret_cast<std::uintptr_t>(buffers[other].data);
            if (address < otherAddress + otherBytes && otherAddress < address + bytes)
            {
                return false;
            }
        }
    }
    return true;
}
} // namespace interop_cpu_particles_detail
using namespace interop_cpu_particles_detail;

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_capture(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16],
    LiberaCpuTopologyLifecycleEvent* events, uint32_t eventCapacity,
    void* eventScratch, uint64_t eventScratchBytes, uint32_t* eventCount,
    LiberaCpuTopologyNode* nodes, uint32_t nodeCapacity,
    void* nodeScratch, uint64_t nodeScratchBytes, uint32_t* nodeCount,
    uint64_t* epoch, uint64_t* token)
{
    using NativeEvent = liberafx::CpuParticleLifecycleEvent;
    using Node = liberafx::topology::Node;
    static_assert(sizeof(LiberaCpuTopologyLifecycleEvent) == 40 &&
        alignof(LiberaCpuTopologyLifecycleEvent) == 8);
    static_assert(offsetof(LiberaCpuTopologyLifecycleEvent, particle) == 8 &&
        offsetof(LiberaCpuTopologyLifecycleEvent, position) == 16);
    static_assert(sizeof(NativeEvent) == 40 && alignof(NativeEvent) <= 8 &&
        std::is_trivially_destructible_v<NativeEvent>);
    static_assert(sizeof(Node) == sizeof(LiberaCpuTopologyNode) && alignof(Node) <= 8 &&
        std::is_trivially_copyable_v<Node> && std::is_trivially_destructible_v<Node>);
    if (eventCount) { *eventCount = 0; }
    if (nodeCount) { *nodeCount = 0; }
    if (epoch) { *epoch = 0; }
    if (token) { *token = 0; }
    auto scope = liberafx::SpawnableScope{};
    if (!eventCount || !nodeCount || !epoch || !token || !systemId ||
        !readCpuParticleScope(containerId, instanceId, scope) ||
        (eventCapacity && (!events || !eventScratch)) ||
        (nodeCapacity && (!nodes || !nodeScratch)))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    auto systemCopy = std::array<std::uint8_t, 16>{};
    std::memcpy(systemCopy.data(), systemId, systemCopy.size());
    if (static_cast<std::uint64_t>(eventCapacity) > std::numeric_limits<std::size_t>::max() / sizeof(NativeEvent) ||
        static_cast<std::uint64_t>(nodeCapacity) > std::numeric_limits<std::size_t>::max() / sizeof(Node))
    {
        return LIBERA_ARITHMETIC_OVERFLOW;
    }
    const auto eventBytes = static_cast<std::size_t>(eventCapacity) * sizeof(NativeEvent);
    const auto nodeBytes = static_cast<std::size_t>(nodeCapacity) * sizeof(Node);
    if (eventScratchBytes < eventBytes || nodeScratchBytes < nodeBytes)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    if (!journalBuffersValid({{{events, eventBytes}, {eventScratch, eventBytes},
        {nodes, nodeBytes}, {nodeScratch, nodeBytes}}}))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        // Array new establishes the array lifetime required for indexing.
        // Zero overhead relies on CWG 2382 and the MSVC/Itanium ABIs.
        auto nativeEvents = eventCapacity ? ::new (eventScratch) NativeEvent[eventCapacity] : nullptr;
        auto nativeNodes = nodeCapacity ? ::new (nodeScratch) Node[nodeCapacity] : nullptr;
        auto nativeEventCount = std::size_t{};
        auto nativeNodeCount = std::size_t{};
        auto nativeEpoch = std::uint64_t{};
        auto nativeToken = std::uint64_t{};
        const auto target = liberafx::SpawnableDebugTarget{hostGeneration, scope};
        const auto result = findSpawnableHost(host)->captureCpuTopologyJournal(target, systemCopy.data(),
            nativeEvents, eventCapacity, nativeEventCount, nativeNodes, nodeCapacity,
            nativeNodeCount, nativeEpoch, nativeToken);
        if (result == liberafx::Result::Ok)
        {
            for (auto index = std::size_t{}; index < nativeEventCount; ++index)
            {
                auto converted = LiberaCpuTopologyLifecycleEvent{};
                converted.kind = static_cast<std::uint32_t>(nativeEvents[index].kind);
                converted.particle = nativeEvents[index].particleId;
                if (nativeEvents[index].kind == liberafx::CpuParticleLifecycleKind::Birth)
                {
                    for (auto axis = 0u; axis < 3; ++axis)
                    {
                        converted.position[axis] = nativeEvents[index].position[axis];
                    }
                }
                events[index] = converted;
            }
            if (nativeNodeCount)
            {
                std::memcpy(nodes, nativeNodes, nativeNodeCount * sizeof(*nodes));
            }
            *eventCount = static_cast<std::uint32_t>(nativeEventCount);
            *nodeCount = static_cast<std::uint32_t>(nativeNodeCount);
            *epoch = nativeEpoch;
            *token = nativeToken;
        }
        for (auto index = std::size_t{}; index < eventCapacity; ++index)
        {
            nativeEvents[index].~NativeEvent();
        }
        for (auto index = std::size_t{}; index < nodeCapacity; ++index)
        {
            nativeNodes[index].~Node();
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_commit(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t container[16],
    uint64_t instance, const uint8_t system[16], uint64_t token)
{
    auto scope = liberafx::SpawnableScope{};
    if (!system || !readCpuParticleScope(container, instance, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult {
        return toLiberaResult(findSpawnableHost(host)->commitCpuTopologyJournal({generation, scope}, system, token));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_abort(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t container[16],
    uint64_t instance, const uint8_t system[16], uint64_t token)
{
    auto scope = liberafx::SpawnableScope{};
    if (!system || !readCpuParticleScope(container, instance, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult {
        return toLiberaResult(findSpawnableHost(host)->abortCpuTopologyJournal({generation, scope}, system, token));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_validate(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t container[16],
    uint64_t instance, const uint8_t system[16], uint64_t epoch)
{
    auto scope = liberafx::SpawnableScope{};
    if (!system || !readCpuParticleScope(container, instance, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult {
        return toLiberaResult(findSpawnableHost(host)->validateCpuTopologyJournal({generation, scope}, system, epoch));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_snapshot(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], LiberaCpuTopologyNode* nodes,
    uint32_t capacity, void* scratch, uint64_t scratchBytes, uint32_t* written)
{
    using Node = liberafx::topology::Node;
    using NodeRef = liberafx::topology::NodeRef;
    static_assert(std::is_standard_layout_v<Node> && std::is_standard_layout_v<NodeRef>);
    static_assert(std::is_trivially_copyable_v<Node> && std::is_trivially_destructible_v<Node>);
    static_assert(sizeof(Node) == sizeof(LiberaCpuTopologyNode) && alignof(Node) <= 8);
    static_assert(offsetof(Node, ref) == 0 && offsetof(NodeRef, scope) == offsetof(LiberaCpuTopologyNode, scope));
    static_assert(offsetof(NodeRef, owner) == offsetof(LiberaCpuTopologyNode, owner));
    static_assert(offsetof(NodeRef, instance) == offsetof(LiberaCpuTopologyNode, instance));
    static_assert(offsetof(NodeRef, generation) == offsetof(LiberaCpuTopologyNode, generation));
    static_assert(offsetof(NodeRef, system) == offsetof(LiberaCpuTopologyNode, system));
    static_assert(offsetof(NodeRef, particle) == offsetof(LiberaCpuTopologyNode, particle));
    static_assert(offsetof(Node, position) == offsetof(LiberaCpuTopologyNode, position));
    static_assert(offsetof(Node, group) == offsetof(LiberaCpuTopologyNode, group));
    static_assert(offsetof(Node, order) == offsetof(LiberaCpuTopologyNode, order));
    if (written)
    {
        *written = 0;
    }
    auto scope = liberafx::SpawnableScope{};
    if (!written || !systemId || !readCpuParticleScope(containerId, instanceId, scope) ||
        (capacity && (!nodes || !scratch)))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    auto systemCopy = std::array<std::uint8_t, 16>{};
    std::memcpy(systemCopy.data(), systemId, systemCopy.size());
    if (static_cast<std::uint64_t>(capacity) > std::numeric_limits<std::size_t>::max() / sizeof(Node))
    {
        return LIBERA_ARITHMETIC_OVERFLOW;
    }
    auto bytes = static_cast<std::size_t>(capacity) * sizeof(Node);
    if (scratchBytes < bytes)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    if (capacity)
    {
        auto scratchAddress = reinterpret_cast<std::uintptr_t>(scratch);
        auto outputAddress = reinterpret_cast<std::uintptr_t>(nodes);
        auto maxAddress = std::numeric_limits<std::uintptr_t>::max();
        if (scratchAddress % 8 != 0 || outputAddress % alignof(LiberaCpuTopologyNode) != 0 ||
            bytes > maxAddress - scratchAddress || bytes > maxAddress - outputAddress)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (scratchAddress < outputAddress + bytes && outputAddress < scratchAddress + bytes)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto target = liberafx::SpawnableDebugTarget{hostGeneration, scope};
        auto nativeHost = findSpawnableHost(host);
        auto count = std::size_t{};
        // A zero-capacity snapshot validates the generation, host state and
        // scope using the snapshot's own rules, before scratch is touched.
        // InsufficientWork here means that this valid system has live nodes.
        auto result = nativeHost->cpuTopologySnapshot(target, systemCopy.data(), nullptr, 0, count);
        if (result != liberafx::Result::InsufficientWork)
        {
            return toLiberaResult(result);
        }
        auto liveCount = std::size_t{};
        result = nativeHost->cpuParticleCount(scope, systemCopy.data(), liveCount);
        if (result != liberafx::Result::Ok)
        {
            return toLiberaResult(result);
        }
        if (!liveCount)
        {
            return LIBERA_INTERNAL_ERROR;
        }
        if (liveCount > capacity)
        {
            return LIBERA_INSUFFICIENT_WORK;
        }
        // guardedSpawnable holds the registry lock across validation, count
        // and copy, checks the owner and excludes pending debug jobs. No host
        // operation or callback runs between these reads.
        // Zero overhead relies on CWG 2382 and the MSVC/Itanium ABIs.
        auto nativeNodes = ::new (scratch) Node[liveCount];
        result = nativeHost->cpuTopologySnapshot(target, systemCopy.data(), nativeNodes, liveCount, count);
        if (result == liberafx::Result::Ok && count != liveCount)
        {
            result = liberafx::Result::NotReady;
        }
        if (result == liberafx::Result::Ok)
        {
            std::memcpy(nodes, nativeNodes, count * sizeof(*nodes));
        }
        for (auto index = std::size_t{}; index < liveCount; ++index)
        {
            nativeNodes[index].~Node();
        }
        if (result == liberafx::Result::Ok)
        {
            *written = static_cast<std::uint32_t>(count);
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_sample(
    LiberaSpawnableHostHandle host, uint32_t field, const double* positions, uint64_t count, double* out)
{
    if ((count && (!positions || !out)) || count > (1ull << 22)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->sampleWorldField(field, positions, static_cast<std::size_t>(count), out));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_freeze(
    LiberaSpawnableHostHandle host, uint32_t index, float* points, uint64_t pointCapacity, uint64_t* pointFloats,
    uint32_t* indices, uint64_t indexCapacity, uint64_t* indexCount, uint32_t* primitive)
{
    if (!pointFloats || !indexCount || !primitive) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto values = std::vector<float>{};
        auto corners = std::vector<std::uint32_t>{};
        auto kind = std::uint8_t{};
        if (const auto status = findSpawnableHost(host)->freezePointSet(index, values, corners, kind); status != liberafx::Result::Ok)
            return toLiberaResult(status);
        *pointFloats = values.size();
        *indexCount = corners.size();
        *primitive = kind;
        if (!points || pointCapacity < values.size() || (!corners.empty() && (!indices || indexCapacity < corners.size())))
            return LIBERA_INSUFFICIENT_WORK;
        std::copy(values.begin(), values.end(), points);
        std::copy(corners.begin(), corners.end(), indices);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_grid(
    LiberaSpawnableHostHandle host, uint32_t field, uint32_t outDims[3], double* outCell,
    float* values, uint64_t capacity, uint64_t* outCount)
{
    if (!outDims || !outCell || !outCount) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto xyz = std::vector<float>{};
        auto cell = 0.0;
        std::uint32_t dims[3]{};
        const auto result = findSpawnableHost(host)->cpuWorldFieldGrid(field, dims, cell, xyz);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        *outCount = xyz.size();
        for (auto k = 0; k < 3; ++k) outDims[k] = dims[k];
        *outCell = cell;
        if (!values) return LIBERA_OK;
        if (capacity < xyz.size()) return LIBERA_INVALID_ARGUMENT;
        std::copy(xyz.begin(), xyz.end(), values);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t* id, uint32_t* outCount)
{
    if (!id || !outCount)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto count = std::size_t{};
        auto result = findSpawnableHost(host)->cpuParticleCount(id, count);
        if (result == liberafx::Result::Ok)
        {
            *outCount = static_cast<std::uint32_t>(count);
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_timing(
    LiberaSpawnableHostHandle host, const uint8_t* containerId, uint64_t instanceId,
    const uint8_t* systemId, uint32_t index, double* age, double* life)
{
    if (!containerId || !systemId || !age || !life) return LIBERA_INVALID_ARGUMENT;
    *age = 0; *life = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto timing = liberafx::CpuParticleTiming{};
        const auto result = findSpawnableHost(host)->cpuParticleTiming(scope,systemId,index,timing);
        if (result == liberafx::Result::Ok) { *age = timing.age; *life = timing.life; }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t* containerId,
    uint64_t instanceId, const uint8_t* systemId, uint32_t* outCount)
{
    if (!containerId || !systemId || !outCount)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *outCount = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto count = std::size_t{};
        auto result =
            findSpawnableHost(host)->cpuParticleCount(scope, systemId, count);
        if (result == liberafx::Result::Ok)
        {
            if (count > UINT32_MAX)
            {
                return LIBERA_ARITHMETIC_OVERFLOW;
            }
            *outCount = static_cast<std::uint32_t>(count);
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t* containerId,
    uint64_t instanceId, const uint8_t* systemId, uint32_t index,
    LiberaCpuParticleSnapshot* out)
{
    if (!containerId || !systemId || !out)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto snapshot = liberafx::CpuParticleSnapshot{};
        auto result = findSpawnableHost(host)->cpuParticleAt(
            scope, systemId, index, snapshot);
        if (result == liberafx::Result::Ok)
        {
            static_assert(sizeof(snapshot) == sizeof(*out));
            std::memcpy(out, &snapshot, sizeof(snapshot));
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_host_scoped_cpu_particle_pop_event(
    LiberaSpawnableHostHandle host, const uint8_t* containerId,
    uint64_t instanceId, LiberaCpuParticleEvent* out, uint32_t* hasEvent)
{
    if (!containerId || !out || !hasEvent)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    *hasEvent = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto event = liberafx::CpuParticleEvent{};
        *hasEvent =
            findSpawnableHost(host)->popCpuParticleEvent(scope, event) ? 1u : 0u;
        if (*hasEvent)
        {
            static_assert(sizeof(event) == sizeof(*out));
            std::memcpy(out, &event, sizeof(event));
        }
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleSnapshot* snapshots,
    LiberaCpuParticleTiming* timings, uint32_t capacity, uint32_t* written)
{
    if (written) *written=0;
    auto scope=liberafx::SpawnableScope{};
    if (!systemId || !snapshots || !written || capacity==0 || capacity>256 ||
        !readCpuParticleScope(containerId,instanceId,scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host,[&]() -> LiberaResult {
        std::array<liberafx::CpuParticleSnapshot,256> particles;
        std::array<liberafx::CpuParticleTiming,256> clocks;
        std::size_t count=0;
        const auto status=findSpawnableHost(host)->cpuParticleRead(scope,systemId,first,particles.data(),
            timings ? clocks.data() : nullptr,capacity,count);
        if (status==liberafx::Result::Ok) {
            static_assert(sizeof(particles[0])==sizeof(*snapshots));
            static_assert(sizeof(clocks[0])==sizeof(*timings));
            std::memcpy(snapshots,particles.data(),count*sizeof(*snapshots));
            if (timings) std::memcpy(timings,clocks.data(),count*sizeof(*timings));
            *written=static_cast<uint32_t>(count);
        }
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_render(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaRenderParticle* particles,
    uint32_t capacity, uint32_t* written, double* custom, uint32_t customStride)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !particles || !written || capacity == 0 || capacity > 256 ||
        (customStride != 0 && !custom) || customStride > 4096 ||
        !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        static_assert(sizeof(liberafx::RenderParticle) == sizeof(LiberaRenderParticle));
        std::size_t count = 0;
        const auto status = findSpawnableHost(host)->cpuParticleReadRender(scope, systemId, first,
            reinterpret_cast<liberafx::RenderParticle*>(particles), capacity, count,
            customStride ? custom : nullptr, customStride);
        if (status == liberafx::Result::Ok) *written = static_cast<uint32_t>(count);
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleMaterialValues* values,
    uint32_t capacity, uint32_t* written)
{
    return libera_spawnable_host_scoped_cpu_particle_read_material_mapped(host, containerId, instanceId,
        systemId, first, nullptr, values, capacity, written);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LiberaCpuParticleMaterialValues* values, uint32_t capacity, uint32_t* written)
{
    if (written)
    {
        *written = 0;
    }
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !values || !written || capacity == 0 || capacity > 256 ||
        !readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult {
        std::array<LiberaParticleMaterialValues, 256> batch;
        std::size_t count = 0;
        const auto status = findSpawnableHost(host)->cpuParticleReadMaterial(scope, systemId, first, batch.data(), capacity, count, customSlots);
        if (status == liberafx::Result::Ok)
        {
            static_assert(sizeof(batch[0]) == sizeof(*values));
            std::memcpy(values, batch.data(), count * sizeof(*values));
            *written = static_cast<uint32_t>(count);
        }
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension, uint32_t* width, uint32_t* height, uint64_t* floats)
{
    if (!width || !height || !floats || particles > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    *width = *height = 0; *floats = 0;
    const auto layout = liberafx::procedural::particleCustomTextureLayout(static_cast<std::size_t>(particles), channels, maxDimension);
    if (!layout) return LIBERA_INVALID_ARGUMENT;
    *width = static_cast<uint32_t>(layout.width); *height = static_cast<uint32_t>(layout.height); *floats = layout.floats;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_custom(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float* values, uint32_t capacity, uint32_t* written)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !slots || !values || !written || slotCount == 0 || slotCount > 1000000 || capacity == 0 || capacity > 256 ||
        !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto count = std::size_t{};
        const auto status = findSpawnableHost(host)->cpuParticleReadMaterialCustom(scope, systemId, first, slots, slotCount, values, capacity, count);
        if (status == liberafx::Result::Ok) *written = static_cast<uint32_t>(count);
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t* id, uint32_t index, LiberaCpuParticleSnapshot* out)
{
    if (!id || !out)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto snapshot = liberafx::CpuParticleSnapshot{};
        auto result = findSpawnableHost(host)->cpuParticleAt(id, index, snapshot);
        if (result == liberafx::Result::Ok)
        {
            static_assert(sizeof(snapshot) == sizeof(*out));
            std::memcpy(out, &snapshot, sizeof(snapshot));
        }
        return toLiberaResult(result);
    });
}
namespace interop_cpu_particles_detail {
// 0 meshes, 1 skeletal meshes, 2 Engine Spline slots (maxima filled), 3 External Points slots, 4 #102 textures.
LiberaResult writeIdentities(LiberaSpawnableHostHandle host, int which, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count,
    uint32_t* maxima = nullptr, uint32_t maximaCapacity = 0)
{
    if (bytes) *bytes = 0;
    if (count) *count = 0;
    if (!bytes || !count || (!buffer && capacity != 0) || (!maxima && maximaCapacity != 0)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        const auto* found = findSpawnableHost(host);
        auto identities = std::vector<std::string>{};
        auto most = std::vector<uint32_t>{};
        if (which == 0) identities = found->pointSetMeshIdentities();
        else if (which == 1) identities = found->pointSetSkinnedMeshIdentities();
        else if (which == 3) identities = found->pointSetPointSlots();
        else if (which == 4) identities = found->pointSetTextureIdentities();
        else
            for (const auto& slot : found->pointSetCurveSlots())
            {
                identities.push_back(slot.name);
                most.push_back(slot.count);
            }
        if (maxima)
        {
            if (most.size() > maximaCapacity)
            {
                *count = static_cast<uint32_t>(most.size());
                return LIBERA_INSUFFICIENT_WORK;
            }
            std::copy(most.begin(), most.end(), maxima);
        }
        auto total = std::size_t{};
        for (const auto& identity : identities) total += identity.size() + 1;
        *bytes = static_cast<uint32_t>(total);
        *count = static_cast<uint32_t>(identities.size());
        if (total > capacity) return LIBERA_INSUFFICIENT_WORK;
        for (const auto& identity : identities)
        {
            std::memcpy(buffer, identity.c_str(), identity.size() + 1);
            buffer += identity.size() + 1;
        }
        return LIBERA_OK;
    });
}
} // namespace interop_cpu_particles_detail
using namespace interop_cpu_particles_detail;
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 0, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_texture_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 4, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_texture(
    LiberaSpawnableHostHandle host, const char* identity, uint32_t width, uint32_t height, const uint8_t* rgba, uint32_t srgb)
{
    if (!identity || (!rgba && width != 0 && height != 0) || srgb > 1) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetTexture(identity, width, height, rgba, srgb == 1));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_curve_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* maxima, uint32_t maximaCapacity,
    uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 2, buffer, capacity, bytes, count, maxima, maximaCapacity);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_point_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 3, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_curve(
    LiberaSpawnableHostHandle host, const char* slot, uint32_t index, uint32_t type, uint32_t closed, const float* knots, uint32_t count)
{
    if (!slot || (!knots && count) || closed > 1) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetCurve(slot, index, type, closed == 1, knots, count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_points(
    LiberaSpawnableHostHandle host, const char* slot, const LiberaProceduralModelVertex* vertices, uint32_t count)
{
    if (!slot || (!vertices && count)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetPoints(slot, vertices, count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_skinned_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 1, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_skin(
    LiberaSpawnableHostHandle host, const char* identity, const uint16_t* bones, const float* weights, uint32_t vertexCount,
    uint32_t boneCount, const char* boneNames, uint32_t boneNamesBytes)
{
    if (!identity || ((!bones || !weights) && vertexCount) || (!boneNames && boneNamesBytes)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshSkin(identity, bones, weights, vertexCount, boneCount,
            boneNames, boneNamesBytes));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_sections(
    LiberaSpawnableHostHandle host, const char* identity, const uint32_t* first, uint32_t sectionCount,
    const char* names, uint32_t namesBytes)
{
    if (!identity || (!first && sectionCount) || (!names && namesBytes)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshSections(identity, first, sectionCount, names, namesBytes));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_pose(
    LiberaSpawnableHostHandle host, const char* identity, const float* matrices, uint32_t boneCount)
{
    if (!identity || !matrices) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshPose(identity, matrices, boneCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morphs(
    LiberaSpawnableHostHandle host, const char* identity, const float* deltas, uint32_t vertexCount, uint32_t morphCount)
{
    if (!identity || (!deltas && vertexCount)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshMorphs(identity, deltas, vertexCount, morphCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morph_weights(
    LiberaSpawnableHostHandle host, const char* identity, const float* weights, uint32_t morphCount)
{
    if (!identity || !weights) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshMorphWeights(identity, weights, morphCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh(
    LiberaSpawnableHostHandle host, const char* identity, const LiberaProceduralModelVertex* vertices, uint32_t vertexCount,
    const uint32_t* indices, uint32_t indexCount)
{
    if (!identity || (!vertices && vertexCount) || (!indices && indexCount)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMesh(identity, vertices, vertexCount, indices, indexCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_field_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LiberaCpuParticleSnapshot* out, uint32_t capacity, uint32_t* written)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!out || !written || capacity == 0 || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        static_assert(sizeof(liberafx::CpuParticleSnapshot) == sizeof(*out));
        auto count = std::size_t{};
        const auto result = findSpawnableHost(host)->cpuFieldRead(scope, field, first,
            reinterpret_cast<liberafx::CpuParticleSnapshot*>(out), nullptr, capacity, count);
        *written = static_cast<uint32_t>(count);
        return toLiberaResult(result);
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_gpu_data(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t* out, uint32_t capacity, uint32_t* words)
{
    if (words) *words = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!words || (capacity != 0 && !out) || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        const std::uint32_t* data = nullptr;
        auto size = std::size_t{};
        const auto result = findSpawnableHost(host)->worldFieldGpuData(scope, data, size);
        if (result == liberafx::Result::InvalidHandle) return LIBERA_OK; // no CPU world: nothing to upload
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        if (size > UINT32_MAX) return LIBERA_INVALID_ARGUMENT;
        *words = static_cast<uint32_t>(size);
        if (size != 0 && capacity != 0) std::memcpy(out, data, sizeof(std::uint32_t) * (capacity < size ? capacity : size));
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count)
{
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setGpuFieldSource(source, tags, tagCount, points,
            reinterpret_cast<const std::uint64_t*>(ids), count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected)
{
    if (!collected) return LIBERA_INVALID_ARGUMENT;
    *collected = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *collected = findSpawnableHost(host)->gpuFieldSourceCollected(source) ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* domainToEffect, const double* boxMin, const double* boxSize, const uint32_t* dims,
    const float* cells)
{
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setFluidFieldSource(source, tags, tagCount, domainToEffect,
            boxMin, boxSize, dims, cells));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected)
{
    if (!collected) return LIBERA_INVALID_ARGUMENT;
    *collected = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *collected = findSpawnableHost(host)->fluidFieldSourceCollected(source) ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_pop_event(
    LiberaSpawnableHostHandle host, LiberaCpuParticleEvent* out, uint32_t* hasEvent)
{
    if (!out || !hasEvent)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto event = liberafx::CpuParticleEvent{};
        *hasEvent = findSpawnableHost(host)->popCpuParticleEvent(event) ? 1u : 0u;
        if (*hasEvent != 0)
        {
            static_assert(sizeof(event) == sizeof(*out));
            std::memcpy(out, &event, sizeof(event));
        }
        return LIBERA_OK;
    });
}
