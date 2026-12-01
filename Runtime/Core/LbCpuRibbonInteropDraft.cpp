#error "CPU Ribbon interop draft is disabled: registry reentrancy, worker exclusion and pool ownership are unresolved"
#include "LbCpuRibbonInteropDraftInternal.h"
#include "LbInteropInternal.h"
#include "liberafx/LbCpuRibbonOwner.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <vector>

namespace liberafx::ribbon_interop_draft {
using namespace liberafx::topology;
using namespace liberafx::interop_detail;

struct Entry final {
    std::uint64_t id = 0;
    SpawnableDebugTarget target{};
    std::array<std::uint8_t, 16> system{};
    std::uint32_t relation = 0;
    std::shared_ptr<CpuRibbonLifetime> lifetime;
    std::vector<RibbonProfileKey> keys;
    bool drawable = false;
    bool retryable = false;
    std::uint32_t keyShortage = 0;
};

struct Context final {
    std::thread::id thread = std::this_thread::get_id();
    std::shared_ptr<SpawnableHost> host;
    std::shared_ptr<SpawnableHostPool> pool;
    SpawnableHostLease lease{};
    std::uint64_t generation = 0;
    std::vector<Entry> entries;
    auto resolve(SpawnableHost*& out) const noexcept -> Result
    {
        out = nullptr;
        if (pool)
        {
            return pool->lookup(lease, out);
        }
        out = host.get();
        return out ? Result::Ok : Result::InvalidHandle;
    }
};

static std::unordered_map<std::uint64_t, std::unique_ptr<Context>> contexts;

auto aligned(const void* ptr, std::size_t alignment) noexcept -> bool
{
    return ptr && reinterpret_cast<std::uintptr_t>(ptr) % alignment == 0;
}

struct Span final { std::uintptr_t first = 0, last = 0; };
auto span(const void* ptr, std::size_t count, std::size_t element, std::size_t alignment, Span& out) noexcept -> bool
{
    out = {};
    if (!count)
    {
        return !ptr || aligned(ptr, alignment);
    }
    if (!aligned(ptr, alignment) || count > (std::numeric_limits<std::uintptr_t>::max)() / element)
    {
        return false;
    }
    const auto start = reinterpret_cast<std::uintptr_t>(ptr);
    const auto bytes = count * element;
    if (bytes > (std::numeric_limits<std::uintptr_t>::max)() - start)
    {
        return false;
    }
    out = {start, start + bytes};
    return true;
}
auto overlap(Span a, Span b) noexcept -> bool
{
    return a.first != a.last && b.first != b.last && a.first < b.last && b.first < a.last;
}

auto readLimits(const LibraRibbonDraftLimits& in, CpuRibbonLimits& out) noexcept -> bool
{
    const auto max = (std::numeric_limits<std::size_t>::max)();
    const auto values = std::array<std::uint64_t, 11>{in.events, in.nodes, in.edges, in.groups, in.paths,
        in.pathIndices, in.points, in.vertices, in.indices, in.profileKeys, in.preparedPoints};
    for (const auto value : values)
    {
        if (value > max)
        {
            return false;
        }
    }
    out = {static_cast<std::size_t>(in.events), static_cast<std::size_t>(in.nodes),
        static_cast<std::size_t>(in.edges), static_cast<std::size_t>(in.groups),
        static_cast<std::size_t>(in.paths), static_cast<std::size_t>(in.pathIndices),
        static_cast<std::size_t>(in.points), static_cast<std::size_t>(in.vertices),
        static_cast<std::size_t>(in.indices), static_cast<std::size_t>(in.profileKeys),
        static_cast<std::size_t>(in.preparedPoints)};
    return true;
}
auto writeLimits(const CpuRibbonLimits& value) noexcept -> LibraRibbonDraftLimits
{
    return {value.events, value.nodes, value.edges, value.groups, value.paths, value.pathIndices,
        value.points, value.vertices, value.indices, value.profileKeys, value.preparedPoints};
}
auto contextFor(std::uint64_t id, Context*& out) noexcept -> LibraResult
{
    out = nullptr;
    const auto found = contexts.find(id);
    if (found == contexts.end())
    {
        return LIBRA_INVALID_HANDLE;
    }
    if (found->second->thread != std::this_thread::get_id())
    {
        return LIBRA_BUSY;
    }
    out = found->second.get();
    return LIBRA_OK;
}
auto entryFor(Context& context, std::uint64_t id) noexcept -> Entry*
{
    for (auto& entry : context.entries)
    {
        if (entry.id && entry.id == id)
        {
            return &entry;
        }
    }
    return nullptr;
}
auto registeredHost(SpawnableHost* host, const Context* except = nullptr) noexcept -> bool
{
    for (const auto& pair : contexts)
    {
        if (pair.second.get() == except)
        {
            continue;
        }
        auto value = static_cast<SpawnableHost*>(nullptr);
        if (pair.second->resolve(value) == Result::Ok && value == host)
        {
            return true;
        }
    }
    return false;
}
auto registerContext(std::unique_ptr<Context> context, std::uint64_t& out) noexcept -> Result
{
    out = 0;
    try
    {
        auto lock = std::lock_guard<std::mutex>(registryMutex);
        auto host = static_cast<SpawnableHost*>(nullptr);
        auto result = context->resolve(host);
        if (result != Result::Ok)
        {
            return result;
        }
        if (registeredHost(host))
        {
            return Result::InvalidHandle;
        }
        if (!nextHandle)
        {
            return Result::CounterOverflow;
        }
        context->generation = host->debugGeneration();
        const auto id = nextHandle++;
        contexts.emplace(id, std::move(context));
        out = id;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
auto registerHost(std::shared_ptr<SpawnableHost> host, std::size_t scopeCapacity,
    std::uint64_t& out) noexcept -> Result
{
    out = 0;
    if (!host)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto context = std::make_unique<Context>();
        context->host = std::move(host);
        context->entries.resize(scopeCapacity);
        return registerContext(std::move(context), out);
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
auto registerPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    std::size_t scopeCapacity, std::uint64_t& out) noexcept -> Result
{
    out = 0;
    if (!pool)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto context = std::make_unique<Context>();
        context->pool = std::move(pool);
        context->lease = lease;
        context->entries.resize(scopeCapacity);
        return registerContext(std::move(context), out);
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
auto activeHost(Context& context, SpawnableHost*& host) noexcept -> LibraResult
{
    const auto status = context.resolve(host);
    if (status != Result::Ok)
    {
        return toLibraResult(status);
    }
    return host->debugGeneration() == context.generation ? LIBRA_OK : LIBRA_INVALID_HANDLE;
}

struct Copy final {
    LibraRibbonDraftPacket packet{};
    LibraRibbonDraftPath* paths = nullptr;
    LibraSpriteVertex* vertices = nullptr;
    std::uint32_t* indices = nullptr;
    std::uint32_t pathCapacity = 0, vertexCapacity = 0, indexCapacity = 0;
    std::uint64_t epoch = 0, revision = 0;
    bool copy = false;
};
auto visitPacket(void* raw, const CpuRibbonPacket& packet) noexcept -> Result
{
    auto& out = *static_cast<Copy*>(raw);
    const auto maximum = (std::numeric_limits<std::uint32_t>::max)();
    if (packet.pathCount > maximum || packet.vertexCount > maximum || packet.indexCount > maximum)
    {
        return Result::ArithmeticOverflow;
    }
    if (out.copy && (out.epoch != packet.epoch || out.revision != packet.geometryRevision))
    {
        return Result::NotReady;
    }
    if (out.copy && (out.pathCapacity < packet.pathCount || out.vertexCapacity < packet.vertexCount ||
        out.indexCapacity < packet.indexCount))
    {
        return Result::InsufficientWork;
    }
    out.packet = {packet.epoch, packet.geometryRevision, packet.effectTime, static_cast<std::uint32_t>(packet.mode),
        static_cast<std::uint32_t>(packet.pathCount), static_cast<std::uint32_t>(packet.vertexCount),
        static_cast<std::uint32_t>(packet.indexCount)};
    if (out.copy)
    {
        for (auto index = std::size_t{}; index < packet.pathCount; ++index)
        {
            const auto& path = packet.paths[index];
            out.paths[index] = {path.vertexOffset, path.vertexCount, path.indexOffset, path.indexCount};
        }
        if (packet.vertexCount)
        {
            std::copy_n(packet.vertices, packet.vertexCount, out.vertices);
        }
        if (packet.indexCount)
        {
            std::copy_n(packet.indices, packet.indexCount, out.indices);
        }
    }
    return Result::Ok;
}
}

using namespace liberafx;
using namespace liberafx::topology;
using namespace liberafx::interop_detail;
using namespace liberafx::ribbon_interop_draft;

uint32_t LIBRA_INTEROP_CALL libra_ribbon_draft_abi_version(void)
{
    return 1;
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_acquire(uint64_t contextId, const LibraRibbonDraftScope* scope,
    uint32_t relation, const LibraRibbonDraftLimits* limits, uint64_t* lease)
{
    if (!aligned(scope, alignof(LibraRibbonDraftScope)) || !aligned(limits, alignof(LibraRibbonDraftLimits)) ||
        !aligned(lease, alignof(uint64_t)))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    auto a = Span{}, b = Span{}, c = Span{};
    if (!span(scope, 1, sizeof(*scope), alignof(LibraRibbonDraftScope), a) ||
        !span(limits, 1, sizeof(*limits), alignof(LibraRibbonDraftLimits), b) ||
        !span(lease, 1, sizeof(*lease), alignof(uint64_t), c) ||
        overlap(a, b) || overlap(a, c) || overlap(b, c))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    *lease = 0;
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto host = static_cast<SpawnableHost*>(nullptr);
        status = activeHost(*context, host);
        if (status != LIBRA_OK) return status;
        auto nativeLimits = CpuRibbonLimits{};
        if (!readLimits(*limits, nativeLimits)) return LIBRA_INVALID_ARGUMENT;
        auto target = SpawnableDebugTarget{};
        auto scoped = SpawnableScope{};
        std::memcpy(scoped.containerId, scope->container, 16);
        scoped.instanceId = scope->instance;
        const auto zeroContainer = std::all_of(std::begin(scope->container), std::end(scope->container),
            [](auto value) { return value == 0; });
        if ((scope->instance == 0) != zeroContainer) return LIBRA_INVALID_ARGUMENT;
        scoped.kind = scope->instance ? SpawnableScopeKind::Instance : SpawnableScopeKind::Effect;
        const auto targetResult = host->debugTarget(scoped, target);
        if (targetResult != Result::Ok) return toLibraResult(targetResult);
        auto freeEntry = static_cast<Entry*>(nullptr);
        for (auto& item : context->entries)
        {
            if (!item.id)
            {
                if (!freeEntry) freeEntry = &item;
                continue;
            }
            if (item.target.scope.instanceId == scope->instance &&
                std::memcmp(item.target.scope.containerId, scope->container, 16) == 0 &&
                std::memcmp(item.system.data(), scope->system, 16) == 0)
            {
                if (item.relation != relation) return LIBRA_INVALID_ARGUMENT;
                *lease = item.id;
                return LIBRA_OK;
            }
        }
        if (!freeEntry) return LIBRA_INSUFFICIENT_WORK;
        if (!nextHandle) return LIBRA_COUNTER_OVERFLOW;
        auto candidate = Entry{};
        candidate.keys.resize(nativeLimits.profileKeys);
        auto created = context->pool
            ? CpuRibbonLifetime::createForPool(context->pool, context->lease, target, scope->system, relation,
                nativeLimits, candidate.lifetime)
            : CpuRibbonLifetime::createForHost(context->host, target, scope->system, relation,
                nativeLimits, candidate.lifetime);
        if (created != Result::Ok) return toLibraResult(created);
        candidate.id = nextHandle++;
        candidate.target = target;
        candidate.relation = relation;
        std::copy_n(scope->system, 16, candidate.system.begin());
        *freeEntry = std::move(candidate);
        *lease = freeEntry->id;
        return LIBRA_OK;
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_update(uint64_t contextId, uint64_t lease, double width,
    const LibraFlexiblePlaneOptions* plane, uint32_t mode, const LibraRibbonDraftKey* keys, uint32_t keyCount,
    uint32_t minimumSegments, double maxNormalizedStep)
{
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        entry->drawable = false;
        entry->retryable = false;
        entry->keyShortage = 0;
        auto host = static_cast<SpawnableHost*>(nullptr);
        status = activeHost(*context, host);
        if (status != LIBRA_OK) return status;
        auto planeSpan = Span{}, keySpan = Span{};
        if (!span(plane, 1, sizeof(*plane), alignof(LibraFlexiblePlaneOptions), planeSpan) ||
            !span(keys, keyCount, sizeof(*keys), alignof(LibraRibbonDraftKey), keySpan) ||
            overlap(planeSpan, keySpan) || mode > static_cast<uint32_t>(RibbonMode::Cross))
        {
            return LIBRA_INVALID_ARGUMENT;
        }
        auto result = Result::Ok;
        if (!keyCount)
        {
            result = entry->lifetime->update(width, *plane, static_cast<RibbonMode>(mode));
        }
        else
        {
            if (keyCount > entry->keys.size())
            {
                entry->keyShortage = keyCount;
                return LIBRA_INSUFFICIENT_WORK;
            }
            for (auto index = std::size_t{}; index < keyCount; ++index)
            {
                const auto& input = keys[index];
                if (input.reserved || input.interpolation > static_cast<uint32_t>(RibbonProfileInterpolation::Cubic))
                {
                    return LIBRA_INVALID_ARGUMENT;
                }
                entry->keys[index] = {input.distance, input.value, input.inSlope, input.outSlope,
                    input.inWeight, input.outWeight, static_cast<RibbonProfileInterpolation>(input.interpolation)};
            }
            const auto profile = RibbonProfile{entry->keys.data(), keyCount};
            const auto sampling = RibbonProfileSampling{minimumSegments, maxNormalizedStep, 0};
            result = entry->lifetime->update(width, *plane, static_cast<RibbonMode>(mode), profile, sampling);
        }
        entry->drawable = result == Result::Ok;
        const auto capacity = entry->lifetime->capacityDiagnostic();
        entry->retryable = result == Result::InsufficientWork &&
            capacity.stage == CpuRibbonCapacityStage::Geometry && capacity.growRetrySafe;
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_grow(uint64_t contextId, uint64_t lease,
    const LibraRibbonDraftLimits* limits)
{
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        auto host = static_cast<SpawnableHost*>(nullptr);
        status = activeHost(*context, host);
        if (status != LIBRA_OK) { entry->drawable = false; return status; }
        if (!aligned(limits, alignof(LibraRibbonDraftLimits))) return LIBRA_INVALID_ARGUMENT;
        auto nativeLimits = CpuRibbonLimits{};
        if (!readLimits(*limits, nativeLimits)) return LIBRA_INVALID_ARGUMENT;
        auto newKeys = std::vector<RibbonProfileKey>{};
        if (nativeLimits.profileKeys > entry->keys.size())
        {
            newKeys.resize(nativeLimits.profileKeys);
        }
        const auto result = entry->lifetime->grow(nativeLimits);
        if (result == Result::Ok && !newKeys.empty())
        {
            entry->keys.swap(newKeys);
        }
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_retry(uint64_t contextId, uint64_t lease)
{
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        if (!entry->retryable) return LIBRA_NOT_READY;
        entry->drawable = false;
        auto host = static_cast<SpawnableHost*>(nullptr);
        status = activeHost(*context, host);
        if (status != LIBRA_OK) return status;
        const auto result = entry->lifetime->retryGeometry();
        entry->drawable = result == Result::Ok;
        const auto capacity = entry->lifetime->capacityDiagnostic();
        entry->retryable = result == Result::InsufficientWork &&
            capacity.stage == CpuRibbonCapacityStage::Geometry && capacity.growRetrySafe;
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_diagnostic(uint64_t contextId, uint64_t lease,
    LibraRibbonDraftDiagnostic* output)
{
    if (!aligned(output, alignof(LibraRibbonDraftDiagnostic))) return LIBRA_INVALID_ARGUMENT;
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        const auto value = entry->lifetime->capacityDiagnostic();
        auto result = LibraRibbonDraftDiagnostic{};
        result.cause = static_cast<uint32_t>(value.cause);
        result.stage = static_cast<uint32_t>(value.stage);
        result.shortages = value.shortages;
        result.flags = (value.countsValid ? 1u : 0u) | (value.streamCountsValid ? 2u : 0u) |
            (value.requiredValid ? 4u : 0u) | (value.growRetrySafe ? 8u : 0u) |
            (value.requiredComplete ? 16u : 0u);
        result.pendingEvents = value.pendingEvents;
        result.liveNodes = value.liveNodes;
        result.streamsUsed = value.streamsUsed;
        result.streamCapacity = value.streamCapacity;
        result.streamsRequired = value.streamsRequired;
        result.firstRequiredPreparedPoints = value.firstRequiredPreparedPoints;
        result.available = writeLimits(value.available);
        result.required = writeLimits(value.required);
        result.profile = static_cast<uint32_t>(entry->lifetime->profileDiagnostic());
        if (entry->keyShortage)
        {
            // Conversion storage was too small before the owner could validate
            // the new profile. No owner retry is permitted on stale inputs.
            result = {};
            result.cause = static_cast<uint32_t>(CpuRibbonCapacityCause::OwnerCapacity);
            result.stage = static_cast<uint32_t>(CpuRibbonCapacityStage::Preflight);
            result.shortages = CpuRibbonShortageProfileKeys;
            result.available = writeLimits(value.available);
            result.required = result.available;
            result.required.profileKeys = entry->keyShortage;
            result.flags = 4u;
        }
        *output = result;
        return LIBRA_OK;
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_info(uint64_t contextId, uint64_t lease,
    LibraRibbonDraftPacket* packet)
{
    if (!aligned(packet, alignof(LibraRibbonDraftPacket))) return LIBRA_INVALID_ARGUMENT;
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        auto host = static_cast<SpawnableHost*>(nullptr);
        status = activeHost(*context, host);
        if (status != LIBRA_OK) { entry->drawable = false; return status; }
        if (!entry->drawable) return LIBRA_NOT_READY;
        auto copy = Copy{};
        const auto result = entry->lifetime->visit(visitPacket, &copy);
        if (result == Result::Ok) *packet = copy.packet;
        else entry->drawable = false;
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_copy(uint64_t contextId, uint64_t lease,
    uint64_t epoch, uint64_t revision, LibraRibbonDraftPath* paths, uint32_t pathCapacity,
    LibraSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LibraRibbonDraftPacket* packet)
{
    auto spans = std::array<Span, 4>{};
    if (!span(paths, pathCapacity, sizeof(*paths), alignof(LibraRibbonDraftPath), spans[0]) ||
        !span(vertices, vertexCapacity, sizeof(*vertices), alignof(LibraSpriteVertex), spans[1]) ||
        !span(indices, indexCapacity, sizeof(*indices), alignof(uint32_t), spans[2]) ||
        !span(packet, 1, sizeof(*packet), alignof(LibraRibbonDraftPacket), spans[3]))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    for (auto i = std::size_t{}; i < spans.size(); ++i)
    {
        for (auto j = i + 1; j < spans.size(); ++j)
        {
            if (overlap(spans[i], spans[j])) return LIBRA_INVALID_ARGUMENT;
        }
    }
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        auto host = static_cast<SpawnableHost*>(nullptr);
        status = activeHost(*context, host);
        if (status != LIBRA_OK) { entry->drawable = false; return status; }
        if (!entry->drawable) return LIBRA_NOT_READY;
        auto copy = Copy{};
        copy.paths = paths; copy.pathCapacity = pathCapacity;
        copy.vertices = vertices; copy.vertexCapacity = vertexCapacity;
        copy.indices = indices; copy.indexCapacity = indexCapacity;
        copy.epoch = epoch; copy.revision = revision; copy.copy = true;
        const auto result = entry->lifetime->visit(visitPacket, &copy);
        if (result == Result::Ok) *packet = copy.packet;
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_retire(uint64_t contextId, uint64_t lease)
{
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        auto entry = entryFor(*context, lease);
        if (!entry) return LIBRA_INVALID_HANDLE;
        auto host = static_cast<SpawnableHost*>(nullptr);
        const auto resolved = context->resolve(host);
        if (resolved != Result::Ok && resolved != Result::InvalidHandle) return toLibraResult(resolved);
        if (resolved == Result::Ok && host->debugGeneration() == context->generation)
        {
            auto target = SpawnableDebugTarget{};
            const auto state = host->debugTarget(entry->target.scope, target);
            if (state == Result::Ok) return LIBRA_BUSY;
            if (entry->target.scope.kind == SpawnableScopeKind::Effect && state != Result::NotReady)
                return toLibraResult(state);
            if (entry->target.scope.kind == SpawnableScopeKind::Instance && state != Result::InvalidHandle)
                return toLibraResult(state);
        }
        entry->drawable = false;
        const auto result = entry->lifetime->retire();
        if (result == Result::Busy) return LIBRA_BUSY;
        // retire marks the owner terminal before releasing its source. Never
        // restore a usable lease on a release failure.
        *entry = Entry{};
        return toLibraResult(result);
    });
}

LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_close(uint64_t contextId)
{
    return guarded([&]() -> LibraResult {
        auto context = static_cast<Context*>(nullptr);
        const auto status = contextFor(contextId, context);
        if (status != LIBRA_OK) return status;
        for (const auto& entry : context->entries)
        {
            if (entry.id) return LIBRA_BUSY;
        }
        contexts.erase(contextId);
        return LIBRA_OK;
    });
}

namespace liberafx::ribbon_interop_draft {
auto stopAndRetire(std::uint64_t contextId) noexcept -> Result
{
    try
    {
        auto lock = std::lock_guard<std::mutex>(registryMutex);
        auto context = static_cast<Context*>(nullptr);
        const auto status = contextFor(contextId, context);
        if (status == LIBRA_INVALID_HANDLE) return Result::InvalidHandle;
        if (status != LIBRA_OK) return Result::Busy;
        auto host = static_cast<SpawnableHost*>(nullptr);
        const auto resolved = context->resolve(host);
        if (resolved != Result::Ok) return resolved;
        if (host->debugGeneration() != context->generation) return Result::InvalidHandle;
        for (auto& entry : context->entries)
        {
            entry.drawable = false;
        }
        const auto stopped = host->stop();
        if (stopped != Result::Ok) return stopped;
        auto firstFailure = Result::Ok;
        for (auto& entry : context->entries)
        {
            if (!entry.id) continue;
            const auto result = entry.lifetime->retire();
            if (result == Result::Busy)
            {
                if (firstFailure == Result::Ok) firstFailure = result;
                continue;
            }
            // A successful host stop already clears strict claims.
            if (result != Result::Ok && result != Result::InvalidHandle && firstFailure == Result::Ok)
            {
                firstFailure = result;
            }
            entry = Entry{};
        }
        return firstFailure;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
}
