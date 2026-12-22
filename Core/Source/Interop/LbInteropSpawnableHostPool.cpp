#include "LbInteropInternal.h"
#include "liberafx/engine/Host/LbProjectNodes.h"
#include "LbInteropThreads.h"

namespace liberafx::interop_detail {
using HostMap=std::unordered_map<LiberaSpawnableHostHandle,NativeSpawnableHost>;
struct NativeSpawnableHostPool final {
    std::thread::id owner=std::this_thread::get_id();
    std::unique_ptr<liberafx::SpawnableHostPool> pool;
    std::vector<HostMap::node_type> nodes;
    std::size_t reservedHandles=0; // #153: handle buckets reserved for the pool's maximum capacity
    std::uint64_t packageIdentity=0;
};
// #153: one prepared handle node per pool slot; a pool that grew gets nodes for its new slots (allocates, like the
// growth itself).
static void prepareHandleNodes(NativeSpawnableHostPool& owner, std::size_t count) {
    if (owner.nodes.size()>=count) return;
    HostMap spare;
    owner.nodes.reserve(count);
    while (owner.nodes.size()<count) {
        spare.emplace(0, NativeSpawnableHost{});
        owner.nodes.push_back(spare.extract(0));
    }
}
static std::unordered_map<LiberaSpawnableHostPoolHandle,std::shared_ptr<NativeSpawnableHostPool>> hostPools;
static std::size_t reservedPoolCapacity=0;
void reserveSpawnableHostHandles(std::size_t additionalPoolCapacity) {
    if (additionalPoolCapacity>spawnableHosts.max_size()-reservedPoolCapacity ||
        spawnableHosts.size()>=spawnableHosts.max_size()-reservedPoolCapacity-additionalPoolCapacity)
        throw std::bad_alloc{};
    const auto required=spawnableHosts.size()+reservedPoolCapacity+additionalPoolCapacity+1;
    if (static_cast<double>(required)>static_cast<double>(spawnableHosts.bucket_count())*spawnableHosts.max_load_factor())
        spawnableHosts.reserve(required);
}
auto releasePooledSpawnableHost(LiberaSpawnableHostHandle handle) -> LiberaResult {
    auto found=spawnableHosts.find(handle);
    if (found==spawnableHosts.end() || !found->second.poolOwner) return LIBERA_INVALID_HANDLE;
    auto& owner=found->second;
#if defined(_WIN32)
    if (owner.debug && owner.debug->job.pending()) return LIBERA_BUSY;
    owner.debug.reset();
#endif
    auto pool=owner.poolOwner;
    const auto lease=owner.lease;
    const auto result=pool->pool->release(lease);
    if (result==liberafx::Result::Busy) return LIBERA_BUSY;
    owner.pooledHost=nullptr; owner.poolOwner=nullptr; owner.lease={};
    pool->nodes[lease.slot]=spawnableHosts.extract(found);
    return toLiberaResult(result);
}
}
using namespace liberafx::interop_detail;
static auto createSpawnableHostPool(const uint8_t* bytes,uint64_t byteCount,
    const LiberaSpawnableHostPoolOptions* configuration, const LiberaCpuTopologyJournalOptions* journal,
    const LiberaThreads* threads, LiberaSpawnableHostPoolHandle* outPool) -> LiberaResult {
    if (!outPool) return LIBERA_INVALID_ARGUMENT;
    *outPool=0;
    if (!bytes || !byteCount || byteCount>std::numeric_limits<std::size_t>::max()) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            const auto registry = customNodeRegistry();
            if (registry.policyCount && !registry.policies)
            {
                return LIBERA_INVALID_ARGUMENT;
            }
            auto package = liberafx::SpawnablePackage{};
            auto result = liberafx::loadSpawnablePackage(bytes, static_cast<std::size_t>(byteCount), package);
            if (result != liberafx::Result::Ok)
                return toLiberaResult(result);
            auto options = liberafx::SpawnableHostPoolOptions{};
            const auto converted = toThreads(threads, options.threads); // #259
            if (converted != LIBERA_OK) return converted;
            options.registry = registry.descriptors;
            options.registryCount = registry.count;
            if (registry.policyCount)
            {
                options.host.customNodePolicies.assign(registry.policies, registry.policies + registry.policyCount);
            }
            if (configuration)
            {
                if (configuration->capacity) options.capacity = configuration->capacity;
                options.preparationWorkers = configuration->preparationWorkers;
                options.host.eventCapacity = configuration->eventCapacity;
                options.host.instructionBudget = configuration->instructionBudget;
                if (configuration->reserved) return LIBERA_INVALID_ARGUMENT;
                if (configuration->maximumCapacity) options.maximumCapacity = configuration->maximumCapacity;
                options.growthChunk = configuration->growthChunk;
                if (configuration->memoryBudgetBytes > std::numeric_limits<std::size_t>::max())
                    return LIBERA_INVALID_ARGUMENT;
                options.memoryBudgetBytes = static_cast<std::size_t>(configuration->memoryBudgetBytes);
                if (configuration->maxActivePerTemplate)
                    options.host.maxActivePerTemplate = configuration->maxActivePerTemplate;
                if (configuration->memoryBudgetBytesPerTemplate)
                {
                    if (configuration->memoryBudgetBytesPerTemplate > std::numeric_limits<std::size_t>::max())
                        return LIBERA_INVALID_ARGUMENT;
                    options.host.memoryBudgetBytesPerTemplate =
                        static_cast<std::size_t>(configuration->memoryBudgetBytesPerTemplate);
                }
            }
            if (journal)
            {
                options.host.cpuTopologyJournal = true;
                options.host.cpuTopologyJournalCapacityPerSystem = journal->eventCapacityPerSystem;
                options.host.cpuTopologyMaxStreamsPerEpoch = journal->maxStreamsPerEpoch;
            }
            auto owner = std::make_shared<NativeSpawnableHostPool>();
            result = liberafx::SpawnableHostPool::create(package, options, owner->pool);
            if (result != liberafx::Result::Ok)
                return toLiberaResult(result);
            if (!nextHandle)
                return LIBERA_INSUFFICIENT_WORK;
            // Map nodes and buckets are prepared too: acquire rekeys an extracted
            // node instead of allocating a new handle wrapper during playback.
            const auto stats = owner->pool->stats();
            prepareHandleNodes(*owner, stats.capacity);
            owner->reservedHandles = stats.maximumCapacity;
            reserveSpawnableHostHandles(owner->reservedHandles);
#if defined(_WIN32)
            owner->packageIdentity =
                liberafx::host::ExecutionDebugProtocol::programIdentity(bytes, static_cast<std::size_t>(byteCount));
#endif
            const auto handle = nextHandle++;
            reservedPoolCapacity += owner->reservedHandles;
            hostPools.emplace(handle, std::move(owner));
            *outPool = handle;
            return LIBERA_OK;
        });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_create(const uint8_t* bytes, uint64_t byteCount,
    const LiberaSpawnableHostPoolOptions* configuration, LiberaSpawnableHostPoolHandle* outPool)
{
    return createSpawnableHostPool(bytes, byteCount, configuration, nullptr, nullptr, outPool);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_create_ex(const uint8_t* bytes, uint64_t byteCount,
    const LiberaSpawnableHostPoolOptions* configuration, const LiberaCpuTopologyJournalOptions* journal,
    const LiberaThreads* threads, LiberaSpawnableHostPoolHandle* outPool)
{
    return createSpawnableHostPool(bytes, byteCount, configuration, journal, threads, outPool);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_create_with_cpu_topology(
    const uint8_t* bytes, uint64_t byteCount, const LiberaSpawnableHostPoolOptions* configuration,
    const LiberaCpuTopologyJournalOptions* journal, LiberaSpawnableHostPoolHandle* outPool)
{
    if (outPool)
    {
        *outPool = 0;
    }
    if (!journal || journal->version != 1 || journal->reserved != 0)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return createSpawnableHostPool(bytes, byteCount, configuration, journal, nullptr, outPool);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_acquire(LiberaSpawnableHostPoolHandle poolHandle,
    LiberaSpawnableHostHandle* outHost) {
    if (!outHost) return LIBERA_INVALID_ARGUMENT;
    *outHost=0;
    return guarded([&]() -> LiberaResult {
        const auto found=hostPools.find(poolHandle);
        if (found==hostPools.end()) return LIBERA_INVALID_HANDLE;
        auto& owner=*found->second;
        if (owner.owner!=std::this_thread::get_id()) return LIBERA_BUSY;
        if (!nextHandle) return LIBERA_INSUFFICIENT_WORK;
        if (static_cast<double>(spawnableHosts.size()+1)>
            static_cast<double>(spawnableHosts.bucket_count())*spawnableHosts.max_load_factor())
            return LIBERA_INSUFFICIENT_WORK; // Never grow handle buckets on acquire.
        auto lease=liberafx::SpawnableHostLease{}; liberafx::SpawnableHost* host=nullptr;
        const auto status=owner.pool->acquire(lease,host);
        if (status!=liberafx::Result::Ok) return toLiberaResult(status);
        if (lease.slot>=owner.nodes.size()) {
            try { prepareHandleNodes(owner,owner.pool->stats().capacity); }
            catch (...) { (void)owner.pool->release(lease); return LIBERA_INSUFFICIENT_WORK; }
        }
        auto& node=owner.nodes[lease.slot];
        const auto handle=nextHandle++;
        node.key()=handle;
        auto& wrapper=node.mapped();
        wrapper.ownerThread=owner.owner; wrapper.pooledHost=host; wrapper.poolOwner=found->second;
        wrapper.lease=lease; wrapper.packageIdentity=owner.packageIdentity;
        spawnableHosts.insert(std::move(node));
        *outHost=handle;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_stats(LiberaSpawnableHostPoolHandle handle,
    LiberaSpawnableHostPoolStats* outStats) {
    if (!outStats) return LIBERA_INVALID_ARGUMENT;
    *outStats={};
    return guarded([&]() -> LiberaResult {
        const auto found=hostPools.find(handle);
        if (found==hostPools.end()) return LIBERA_INVALID_HANDLE;
        if (found->second->owner!=std::this_thread::get_id()) return LIBERA_BUSY;
        const auto stats=found->second->pool->stats();
        const auto u32=[](std::size_t value) { return static_cast<uint32_t>(std::min<std::size_t>(value,UINT32_MAX)); };
        *outStats={u32(stats.capacity),u32(stats.active),u32(stats.available),u32(stats.preparationWorkers),
            u32(stats.maximumCapacity),u32(stats.growths),u32(stats.exhausted),u32(stats.preparing),
            stats.bytesPerHost,stats.reservedBytes,stats.memoryBudgetBytes};
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_release(LiberaSpawnableHostPoolHandle handle) {
    return guarded([&]() -> LiberaResult {
        const auto found=hostPools.find(handle);
        if (found==hostPools.end()) return LIBERA_INVALID_HANDLE;
        if (found->second->owner!=std::this_thread::get_id()) return LIBERA_BUSY;
        if (found->second->pool->stats().active) return LIBERA_BUSY;
        reservedPoolCapacity-=found->second->reservedHandles;
        hostPools.erase(found); return LIBERA_OK;
    });
}
