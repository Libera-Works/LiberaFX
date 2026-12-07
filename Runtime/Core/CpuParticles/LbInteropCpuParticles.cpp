#include "../LbInteropInternal.h"
#include "liberafx/procedural/LbParticleMaterial.h"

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

namespace {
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
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_capture(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16],
    LibraCpuTopologyLifecycleEvent* events, uint32_t eventCapacity,
    void* eventScratch, uint64_t eventScratchBytes, uint32_t* eventCount,
    LibraCpuTopologyNode* nodes, uint32_t nodeCapacity,
    void* nodeScratch, uint64_t nodeScratchBytes, uint32_t* nodeCount,
    uint64_t* epoch, uint64_t* token)
{
    using NativeEvent = liberafx::CpuParticleLifecycleEvent;
    using Node = liberafx::topology::Node;
    static_assert(sizeof(LibraCpuTopologyLifecycleEvent) == 40 &&
        alignof(LibraCpuTopologyLifecycleEvent) == 8);
    static_assert(offsetof(LibraCpuTopologyLifecycleEvent, particle) == 8 &&
        offsetof(LibraCpuTopologyLifecycleEvent, position) == 16);
    static_assert(sizeof(NativeEvent) == 40 && alignof(NativeEvent) <= 8 &&
        std::is_trivially_destructible_v<NativeEvent>);
    static_assert(sizeof(Node) == sizeof(LibraCpuTopologyNode) && alignof(Node) <= 8 &&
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
        return LIBRA_INVALID_ARGUMENT;
    }
    auto systemCopy = std::array<std::uint8_t, 16>{};
    std::memcpy(systemCopy.data(), systemId, systemCopy.size());
    if (eventCapacity > std::numeric_limits<std::size_t>::max() / sizeof(NativeEvent) ||
        nodeCapacity > std::numeric_limits<std::size_t>::max() / sizeof(Node))
    {
        return LIBRA_ARITHMETIC_OVERFLOW;
    }
    const auto eventBytes = static_cast<std::size_t>(eventCapacity) * sizeof(NativeEvent);
    const auto nodeBytes = static_cast<std::size_t>(nodeCapacity) * sizeof(Node);
    if (eventScratchBytes < eventBytes || nodeScratchBytes < nodeBytes)
    {
        return LIBRA_INSUFFICIENT_WORK;
    }
    if (!journalBuffersValid({{{events, eventBytes}, {eventScratch, eventBytes},
        {nodes, nodeBytes}, {nodeScratch, nodeBytes}}}))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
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
                auto converted = LibraCpuTopologyLifecycleEvent{};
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
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_commit(
    LibraSpawnableHostHandle host, uint64_t generation, const uint8_t container[16],
    uint64_t instance, const uint8_t system[16], uint64_t token)
{
    auto scope = liberafx::SpawnableScope{};
    if (!system || !readCpuParticleScope(container, instance, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult {
        return toLibraResult(findSpawnableHost(host)->commitCpuTopologyJournal({generation, scope}, system, token));
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_abort(
    LibraSpawnableHostHandle host, uint64_t generation, const uint8_t container[16],
    uint64_t instance, const uint8_t system[16], uint64_t token)
{
    auto scope = liberafx::SpawnableScope{};
    if (!system || !readCpuParticleScope(container, instance, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult {
        return toLibraResult(findSpawnableHost(host)->abortCpuTopologyJournal({generation, scope}, system, token));
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_validate(
    LibraSpawnableHostHandle host, uint64_t generation, const uint8_t container[16],
    uint64_t instance, const uint8_t system[16], uint64_t epoch)
{
    auto scope = liberafx::SpawnableScope{};
    if (!system || !readCpuParticleScope(container, instance, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult {
        return toLibraResult(findSpawnableHost(host)->validateCpuTopologyJournal({generation, scope}, system, epoch));
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_snapshot(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], LibraCpuTopologyNode* nodes,
    uint32_t capacity, void* scratch, uint64_t scratchBytes, uint32_t* written)
{
    using Node = liberafx::topology::Node;
    using NodeRef = liberafx::topology::NodeRef;
    static_assert(std::is_standard_layout_v<Node> && std::is_standard_layout_v<NodeRef>);
    static_assert(std::is_trivially_copyable_v<Node> && std::is_trivially_destructible_v<Node>);
    static_assert(sizeof(Node) == sizeof(LibraCpuTopologyNode) && alignof(Node) <= 8);
    static_assert(offsetof(Node, ref) == 0 && offsetof(NodeRef, scope) == offsetof(LibraCpuTopologyNode, scope));
    static_assert(offsetof(NodeRef, owner) == offsetof(LibraCpuTopologyNode, owner));
    static_assert(offsetof(NodeRef, instance) == offsetof(LibraCpuTopologyNode, instance));
    static_assert(offsetof(NodeRef, generation) == offsetof(LibraCpuTopologyNode, generation));
    static_assert(offsetof(NodeRef, system) == offsetof(LibraCpuTopologyNode, system));
    static_assert(offsetof(NodeRef, particle) == offsetof(LibraCpuTopologyNode, particle));
    static_assert(offsetof(Node, position) == offsetof(LibraCpuTopologyNode, position));
    static_assert(offsetof(Node, group) == offsetof(LibraCpuTopologyNode, group));
    static_assert(offsetof(Node, order) == offsetof(LibraCpuTopologyNode, order));
    if (written)
    {
        *written = 0;
    }
    auto scope = liberafx::SpawnableScope{};
    if (!written || !systemId || !readCpuParticleScope(containerId, instanceId, scope) ||
        (capacity && (!nodes || !scratch)))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    auto systemCopy = std::array<std::uint8_t, 16>{};
    std::memcpy(systemCopy.data(), systemId, systemCopy.size());
    if (capacity > std::numeric_limits<std::size_t>::max() / sizeof(Node))
    {
        return LIBRA_ARITHMETIC_OVERFLOW;
    }
    auto bytes = static_cast<std::size_t>(capacity) * sizeof(Node);
    if (scratchBytes < bytes)
    {
        return LIBRA_INSUFFICIENT_WORK;
    }
    if (capacity)
    {
        auto scratchAddress = reinterpret_cast<std::uintptr_t>(scratch);
        auto outputAddress = reinterpret_cast<std::uintptr_t>(nodes);
        auto maxAddress = std::numeric_limits<std::uintptr_t>::max();
        if (scratchAddress % 8 != 0 || outputAddress % alignof(LibraCpuTopologyNode) != 0 ||
            bytes > maxAddress - scratchAddress || bytes > maxAddress - outputAddress)
        {
            return LIBRA_INVALID_ARGUMENT;
        }
        if (scratchAddress < outputAddress + bytes && outputAddress < scratchAddress + bytes)
        {
            return LIBRA_INVALID_ARGUMENT;
        }
    }
    return guardedSpawnable(host, [&]() -> LibraResult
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
            return toLibraResult(result);
        }
        auto liveCount = std::size_t{};
        result = nativeHost->cpuParticleCount(scope, systemCopy.data(), liveCount);
        if (result != liberafx::Result::Ok)
        {
            return toLibraResult(result);
        }
        if (!liveCount)
        {
            return LIBRA_INTERNAL_ERROR;
        }
        if (liveCount > capacity)
        {
            return LIBRA_INSUFFICIENT_WORK;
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
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_particle_count(
    LibraSpawnableHostHandle host, const uint8_t* id, uint32_t* outCount)
{
    if (!id || !outCount)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        auto count = std::size_t{};
        auto result = findSpawnableHost(host)->cpuParticleCount(id, count);
        if (result == liberafx::Result::Ok)
        {
            *outCount = static_cast<std::uint32_t>(count);
        }
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_timing(
    LibraSpawnableHostHandle host, const uint8_t* containerId, uint64_t instanceId,
    const uint8_t* systemId, uint32_t index, double* age, double* life)
{
    if (!containerId || !systemId || !age || !life) return LIBRA_INVALID_ARGUMENT;
    *age = 0; *life = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope)) return LIBRA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LibraResult {
        auto timing = liberafx::CpuParticleTiming{};
        const auto result = findSpawnableHost(host)->cpuParticleTiming(scope,systemId,index,timing);
        if (result == liberafx::Result::Ok) { *age = timing.age; *life = timing.life; }
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_count(
    LibraSpawnableHostHandle host, const uint8_t* containerId,
    uint64_t instanceId, const uint8_t* systemId, uint32_t* outCount)
{
    if (!containerId || !systemId || !outCount)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    *outCount = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        auto count = std::size_t{};
        auto result =
            findSpawnableHost(host)->cpuParticleCount(scope, systemId, count);
        if (result == liberafx::Result::Ok)
        {
            if (count > UINT32_MAX)
            {
                return LIBRA_ARITHMETIC_OVERFLOW;
            }
            *outCount = static_cast<std::uint32_t>(count);
        }
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_at(
    LibraSpawnableHostHandle host, const uint8_t* containerId,
    uint64_t instanceId, const uint8_t* systemId, uint32_t index,
    LibraCpuParticleSnapshot* out)
{
    if (!containerId || !systemId || !out)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        auto snapshot = liberafx::CpuParticleSnapshot{};
        auto result = findSpawnableHost(host)->cpuParticleAt(
            scope, systemId, index, snapshot);
        if (result == liberafx::Result::Ok)
        {
            static_assert(sizeof(snapshot) == sizeof(*out));
            std::memcpy(out, &snapshot, sizeof(snapshot));
        }
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL
libra_spawnable_host_scoped_cpu_particle_pop_event(
    LibraSpawnableHostHandle host, const uint8_t* containerId,
    uint64_t instanceId, LibraCpuParticleEvent* out, uint32_t* hasEvent)
{
    if (!containerId || !out || !hasEvent)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    *hasEvent = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        auto event = liberafx::CpuParticleEvent{};
        *hasEvent =
            findSpawnableHost(host)->popCpuParticleEvent(scope, event) ? 1u : 0u;
        if (*hasEvent)
        {
            static_assert(sizeof(event) == sizeof(*out));
            std::memcpy(out, &event, sizeof(event));
        }
        return LIBRA_OK;
    });
}
LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LibraCpuParticleSnapshot* snapshots,
    LibraCpuParticleTiming* timings, uint32_t capacity, uint32_t* written)
{
    if (written) *written=0;
    auto scope=liberafx::SpawnableScope{};
    if (!systemId || !snapshots || !written || capacity==0 || capacity>256 ||
        !readCpuParticleScope(containerId,instanceId,scope)) return LIBRA_INVALID_ARGUMENT;
    return guardedSpawnable(host,[&]() -> LibraResult {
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
        return toLibraResult(status);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_render(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LibraRenderParticle* particles,
    uint32_t capacity, uint32_t* written, double* custom, uint32_t customStride)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !particles || !written || capacity == 0 || capacity > 256 ||
        (customStride != 0 && !custom) || customStride > 4096 ||
        !readCpuParticleScope(containerId, instanceId, scope)) return LIBRA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LibraResult {
        static_assert(sizeof(liberafx::RenderParticle) == sizeof(LibraRenderParticle));
        std::size_t count = 0;
        const auto status = findSpawnableHost(host)->cpuParticleReadRender(scope, systemId, first,
            reinterpret_cast<liberafx::RenderParticle*>(particles), capacity, count,
            customStride ? custom : nullptr, customStride);
        if (status == liberafx::Result::Ok) *written = static_cast<uint32_t>(count);
        return toLibraResult(status);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_material(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LibraCpuParticleMaterialValues* values,
    uint32_t capacity, uint32_t* written)
{
    return libra_spawnable_host_scoped_cpu_particle_read_material_mapped(host, containerId, instanceId,
        systemId, first, nullptr, values, capacity, written);
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LibraCpuParticleMaterialValues* values, uint32_t capacity, uint32_t* written)
{
    if (written)
    {
        *written = 0;
    }
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !values || !written || capacity == 0 || capacity > 256 ||
        !readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult {
        std::array<LibraParticleMaterialValues, 256> batch;
        std::size_t count = 0;
        const auto status = findSpawnableHost(host)->cpuParticleReadMaterial(scope, systemId, first, batch.data(), capacity, count, customSlots);
        if (status == liberafx::Result::Ok)
        {
            static_assert(sizeof(batch[0]) == sizeof(*values));
            std::memcpy(values, batch.data(), count * sizeof(*values));
            *written = static_cast<uint32_t>(count);
        }
        return toLibraResult(status);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension, uint32_t* width, uint32_t* height, uint64_t* floats)
{
    if (!width || !height || !floats || particles > SIZE_MAX) return LIBRA_INVALID_ARGUMENT;
    *width = *height = 0; *floats = 0;
    const auto layout = liberafx::procedural::particleCustomTextureLayout(static_cast<std::size_t>(particles), channels, maxDimension);
    if (!layout) return LIBRA_INVALID_ARGUMENT;
    *width = static_cast<uint32_t>(layout.width); *height = static_cast<uint32_t>(layout.height); *floats = layout.floats;
    return LIBRA_OK;
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_material_custom(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float* values, uint32_t capacity, uint32_t* written)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !slots || !values || !written || slotCount == 0 || slotCount > 1000000 || capacity == 0 || capacity > 256 ||
        !readCpuParticleScope(containerId, instanceId, scope)) return LIBRA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LibraResult {
        auto count = std::size_t{};
        const auto status = findSpawnableHost(host)->cpuParticleReadMaterialCustom(scope, systemId, first, slots, slotCount, values, capacity, count);
        if (status == liberafx::Result::Ok) *written = static_cast<uint32_t>(count);
        return toLibraResult(status);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_particle_at(
    LibraSpawnableHostHandle host, const uint8_t* id, uint32_t index, LibraCpuParticleSnapshot* out)
{
    if (!id || !out)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        auto snapshot = liberafx::CpuParticleSnapshot{};
        auto result = findSpawnableHost(host)->cpuParticleAt(id, index, snapshot);
        if (result == liberafx::Result::Ok)
        {
            static_assert(sizeof(snapshot) == sizeof(*out));
            std::memcpy(out, &snapshot, sizeof(snapshot));
        }
        return toLibraResult(result);
    });
}
LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_field_read(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LibraCpuParticleSnapshot* out, uint32_t capacity, uint32_t* written)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!out || !written || capacity == 0 || !readCpuParticleScope(containerId, instanceId, scope)) return LIBRA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        static_assert(sizeof(liberafx::CpuParticleSnapshot) == sizeof(*out));
        auto count = std::size_t{};
        const auto result = findSpawnableHost(host)->cpuFieldRead(scope, field, first,
            reinterpret_cast<liberafx::CpuParticleSnapshot*>(out), nullptr, capacity, count);
        *written = static_cast<uint32_t>(count);
        return toLibraResult(result);
    });
}
LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_world_field_gpu_data(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t* out, uint32_t capacity, uint32_t* words)
{
    if (words) *words = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!words || (capacity != 0 && !out) || !readCpuParticleScope(containerId, instanceId, scope)) return LIBRA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        const std::uint32_t* data = nullptr;
        auto size = std::size_t{};
        const auto result = findSpawnableHost(host)->worldFieldGpuData(scope, data, size);
        if (result == liberafx::Result::InvalidHandle) return LIBRA_OK; // no CPU world: nothing to upload
        if (result != liberafx::Result::Ok) return toLibraResult(result);
        if (size > UINT32_MAX) return LIBRA_INVALID_ARGUMENT;
        *words = static_cast<uint32_t>(size);
        if (size != 0 && capacity != 0) std::memcpy(out, data, sizeof(std::uint32_t) * (capacity < size ? capacity : size));
        return LIBRA_OK;
    });
}
LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_gpu_field_source(
    LibraSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count)
{
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        return toLibraResult(findSpawnableHost(host)->setGpuFieldSource(source, tags, tagCount, points,
            reinterpret_cast<const std::uint64_t*>(ids), count));
    });
}
LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_gpu_field_source_collected(
    LibraSpawnableHostHandle host, uint32_t source, uint32_t* collected)
{
    if (!collected) return LIBRA_INVALID_ARGUMENT;
    *collected = 0;
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        *collected = findSpawnableHost(host)->gpuFieldSourceCollected(source) ? 1u : 0u;
        return LIBRA_OK;
    });
}
LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_particle_pop_event(
    LibraSpawnableHostHandle host, LibraCpuParticleEvent* out, uint32_t* hasEvent)
{
    if (!out || !hasEvent)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LibraResult
    {
        auto event = liberafx::CpuParticleEvent{};
        *hasEvent = findSpawnableHost(host)->popCpuParticleEvent(event) ? 1u : 0u;
        if (*hasEvent != 0)
        {
            static_assert(sizeof(event) == sizeof(*out));
            std::memcpy(out, &event, sizeof(event));
        }
        return LIBRA_OK;
    });
}
