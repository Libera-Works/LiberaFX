#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include <algorithm>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace liberafx::host
{
// What the user reads, the same in every engine.
inline constexpr const char *kLbPoolsFull =
    "64 pools are prepared already, and there can be no more: one for each effect with the same settings. This effect and further ones still play, "
    "but each start makes what it needs and takes longer. Prepare only the effects that start often.";
static_assert(kLbMaxPreparedPools == 64, "kLbPoolsFull names the number");
inline constexpr const char *kLbPoolMemoryFull =
    "The prepared effects have reached preparedPoolMemoryMiB of the runtime profile. This effect and further ones still play, but each start makes "
    "what it needs and takes longer. Raise preparedPoolMemoryMiB, or prepare fewer effects or fewer of each.";
struct PreparedPlaybackCache::Impl final
{
    struct Entry final
    {
        std::vector<std::uint8_t> bytes;
        SpawnableHostPoolOptions options;
        std::shared_ptr<SpawnableHostPool> pool;
        std::vector<CustomNodeDescriptor> registry;
    };
    std::vector<Entry> entries;
    std::thread::id owner = std::this_thread::get_id();
    std::size_t maximumCapacity = 0, growthChunk = 0;
    const char *refusal = nullptr; // takeRefusal
    bool toldPools = false, toldMemory = false;
    double idleTrimSeconds = 0; // #153: 0 = automatic shrinking off
    Threads threads{};          // #259: set by setThreads; unset keeps each request's own
    std::shared_ptr<SpawnableHostPoolBudget> budget = std::make_shared<SpawnableHostPoolBudget>();
    // The request as this cache prepares it: its growth limits applied, its shared budget attached.
    SpawnableHostPoolOptions effective(const SpawnableHostPoolOptions &options) const
    {
        auto out = options;
        if (maximumCapacity) out.maximumCapacity = maximumCapacity;
        if (growthChunk) out.growthChunk = growthChunk;
        // #647: the numbers of a component or a script; one out of range means the nearest in it, in every engine.
        out.capacity = std::clamp(out.capacity, std::size_t{1}, kLbMaxPreparedHosts);
        out.preparationWorkers = std::clamp(out.preparationWorkers, std::size_t{1}, kLbMaxPreparationWorkers);
        out.sharedBudget = budget;
        if (threads.parallelFor || threads.background) out.threads = threads;
        return out;
    }
    static bool sameHost(const SpawnableHostOptions &a, const SpawnableHostOptions &b) noexcept
    {
        if (a.eventCapacity != b.eventCapacity || a.instructionBudget != b.instructionBudget ||
            a.cpuParticleBatching != b.cpuParticleBatching || a.maxActivePerTemplate != b.maxActivePerTemplate ||
            a.memoryBudgetBytesPerTemplate != b.memoryBudgetBytesPerTemplate ||
            a.topologyBackend != b.topologyBackend ||
            a.customNodePolicies.size() != b.customNodePolicies.size())
        {
            return false;
        }
        for (auto i = std::size_t{}; i < a.customNodePolicies.size(); ++i)
        {
            const auto &x = a.customNodePolicies[i];
            const auto &y = b.customNodePolicies[i];
            if (!sameCustomNodeDescriptor(x.descriptor, y.descriptor) || x.reusable != y.reusable ||
                x.workerSafe != y.workerSafe || x.parallelPreparation != y.parallelPreparation)
            {
                return false;
            }
        }
        return true;
    }
    static bool sameRegistry(const Entry &entry, const CustomNodeDescriptor *registry, std::size_t count) noexcept
    {
        if (entry.registry.size() != count || (count && !registry))
        {
            return false;
        }
        for (auto i = std::size_t{}; i < count; ++i)
        {
            if (!sameCustomNodeDescriptor(entry.registry[i], registry[i]))
            {
                return false;
            }
        }
        return true;
    }
    static bool matches(const Entry &entry, const std::uint8_t *bytes, std::size_t size,
                        const SpawnableHostPoolOptions &options) noexcept
    {
        return entry.bytes.size() == size && std::equal(entry.bytes.begin(), entry.bytes.end(), bytes) &&
               entry.options.capacity == options.capacity &&
               entry.options.preparationWorkers == options.preparationWorkers &&
               entry.options.maximumCapacity == options.maximumCapacity &&
               entry.options.growthChunk == options.growthChunk &&
               entry.options.memoryBudgetBytes == options.memoryBudgetBytes &&
               sameHost(entry.options.host, options.host) &&
               sameRegistry(entry, options.registry, options.registryCount);
    }
};
PreparedPlaybackCache::PreparedPlaybackCache() : impl_(std::make_unique<Impl>())
{
}
PreparedPlaybackCache::~PreparedPlaybackCache() = default;
Result PreparedPlaybackCache::prepare(const std::uint8_t *bytes, std::size_t size,
                                      const SpawnableHostPoolOptions &requested) noexcept
{
    auto options = SpawnableHostPoolOptions{};
    try { options = impl_->effective(requested); }
    catch (...) { return Result::InsufficientWork; }
    if (impl_->owner != std::this_thread::get_id())
    {
        return Result::Busy;
    }
    if (!bytes || !size)
    {
        return Result::InvalidArgument;
    }
    for (const auto &entry : impl_->entries)
    {
        if (Impl::matches(entry, bytes, size, options))
        {
            return Result::Ok;
        }
    }
    if (impl_->entries.size() >= kLbMaxPreparedPools)
    {
        if (!std::exchange(impl_->toldPools, true)) impl_->refusal = kLbPoolsFull;
        return Result::InsufficientWork;
    }
    try
    {
        auto plan = std::shared_ptr<const EffectPlan>{}; // #394: the one that Play finds
        auto result = processEffectPlans().get(bytes, size, plan);
        if (result != Result::Ok)
        {
            return result;
        }
        auto pool = std::unique_ptr<SpawnableHostPool>{};
        result = SpawnableHostPool::create(std::move(plan), options, pool);
        if (result != Result::Ok)
        {
            if (result == Result::InsufficientWork && impl_->budget->limitBytes && !std::exchange(impl_->toldMemory, true))
                impl_->refusal = kLbPoolMemoryFull;
            return result;
        }
        auto next = Impl::Entry{};
        next.bytes.assign(bytes, bytes + size);
        next.options = options;
        if (options.registryCount)
        {
            next.registry.assign(options.registry, options.registry + options.registryCount);
        }
        next.options.registry = next.registry.data();
        next.pool = std::move(pool);
        impl_->entries.push_back(std::move(next));
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
Result PreparedPlaybackCache::acquire(const std::uint8_t *bytes, std::size_t size,
                                      const SpawnableHostPoolOptions &requested, PlaybackHost &out) noexcept
{
    auto options = SpawnableHostPoolOptions{};
    try { options = impl_->effective(requested); }
    catch (...) { return Result::InsufficientWork; }
    if (impl_->owner != std::this_thread::get_id())
    {
        return Result::Busy;
    }
    if (!bytes || !size || out)
    {
        return Result::InvalidArgument;
    }
    for (const auto &entry : impl_->entries)
    {
        if (!Impl::matches(entry, bytes, size, options))
        {
            continue;
        }
        auto lease = SpawnableHostLease{};
        SpawnableHost *value = nullptr;
        const auto result = entry.pool->acquire(lease, value);
        if (result == Result::Ok)
        {
            out = PlaybackHost(value, PreparedHostDeleter{entry.pool, lease});
        }
        return result == Result::InsufficientWork ? Result::NotReady : result; // the pool has counted it
    }
    return Result::NotReady;
}
void PreparedPlaybackCache::clear() noexcept
{
    if (impl_->owner == std::this_thread::get_id())
    {
        impl_->entries.clear();
        impl_->refusal = nullptr;
        impl_->toldPools = impl_->toldMemory = false;
    }
}
const char *PreparedPlaybackCache::takeRefusal() noexcept
{
    return impl_->owner == std::this_thread::get_id() ? std::exchange(impl_->refusal, nullptr) : nullptr;
}
Result PreparedPlaybackCache::acquireCompatible(const std::uint8_t *bytes, std::size_t size,
                                                const SpawnableHostOptions &host, PlaybackHost &out,
                                                const CustomNodeDescriptor *registry,
                                                std::size_t registryCount) noexcept
{
    if (impl_->owner != std::this_thread::get_id())
    {
        return Result::Busy;
    }
    if (!bytes || !size || out)
    {
        return Result::InvalidArgument;
    }
    for (const auto &entry : impl_->entries)
    {
        if (entry.bytes.size() != size || !std::equal(entry.bytes.begin(), entry.bytes.end(), bytes) ||
            !Impl::sameHost(entry.options.host, host) || !Impl::sameRegistry(entry, registry, registryCount))
        {
            continue;
        }
        SpawnableHost *value = nullptr;
        auto lease = SpawnableHostLease{};
        const auto result = entry.pool->acquire(lease, value);
        if (result == Result::InsufficientWork)
        {
            continue; // the pool has counted it
        }
        if (result == Result::Ok)
        {
            out = PlaybackHost(value, PreparedHostDeleter{entry.pool, lease});
        }
        return result;
    }
    return Result::NotReady;
}
void PreparedPlaybackCache::setLimits(std::size_t maximumCapacity, std::size_t growthChunk,
                                      std::uint64_t memoryBudgetBytes) noexcept
{
    if (impl_->owner != std::this_thread::get_id())
    {
        return;
    }
    impl_->maximumCapacity = std::min(maximumCapacity, kLbMaxPreparedHosts);
    impl_->growthChunk = std::min(growthChunk, kLbMaxPreparedHosts);
    impl_->budget->limitBytes = memoryBudgetBytes;
}
void PreparedPlaybackCache::applyProfile(const profile::RuntimeProfile &profile, HostQualityTier tier) noexcept
{
    const auto maximum = profile.limit(profile::Limit::PreparedHostPool, tier);
    const auto mebibytes = profile.limit(profile::Limit::PreparedPoolMemoryMiB, tier);
    constexpr auto kLbMiB = std::uint64_t{1024 * 1024};
    const auto budget = !mebibytes ? 0
                        : *mebibytes > std::numeric_limits<std::uint64_t>::max() / kLbMiB
                            ? std::numeric_limits<std::uint64_t>::max()
                            : *mebibytes * kLbMiB;
    setLimits(maximum ? static_cast<std::size_t>(std::min<std::uint64_t>(*maximum, kLbMaxPreparedHosts)) : 0, 0,
              budget);
    const auto idle = profile.limit(profile::Limit::PreparedPoolIdleTrimSeconds, tier);
    setIdleTrimSeconds(idle ? static_cast<double>(*idle) : 0.0);
}
Result PreparedPlaybackCache::trim(std::size_t keep) noexcept
{
    if (impl_->owner != std::this_thread::get_id())
    {
        return Result::Busy;
    }
    auto result = Result::Ok;
    for (const auto &entry : impl_->entries)
    {
        const auto status = entry.pool->trim(keep);
        if (status != Result::Ok && result == Result::Ok)
        {
            result = status;
        }
    }
    return result;
}
void PreparedPlaybackCache::setThreads(const Threads &threads) noexcept
{
    if (impl_->owner == std::this_thread::get_id())
    {
        impl_->threads = threads;
    }
}
void PreparedPlaybackCache::setIdleTrimSeconds(double seconds) noexcept
{
    if (impl_->owner == std::this_thread::get_id())
    {
        impl_->idleTrimSeconds = seconds > 0 ? seconds : 0.0;
    }
}
Result PreparedPlaybackCache::update() noexcept
{
    if (impl_->owner != std::this_thread::get_id())
    {
        return Result::Busy;
    }
    if (!(impl_->idleTrimSeconds > 0))
    {
        return Result::Ok;
    }
    auto result = Result::Ok;
    for (const auto &entry : impl_->entries)
    {
        const auto status = entry.pool->trimIfIdle(impl_->idleTrimSeconds);
        if (status != Result::Ok && result == Result::Ok)
        {
            result = status;
        }
    }
    return result;
}
PreparedPlaybackStats PreparedPlaybackCache::stats() const noexcept
{
    auto out = PreparedPlaybackStats{};
    if (impl_->owner != std::this_thread::get_id())
    {
        return out;
    }
    for (const auto &entry : impl_->entries)
    {
        const auto pool = entry.pool->stats();
        ++out.pools;
        out.hosts += pool.capacity;
        out.active += pool.active;
        out.available += pool.available;
        out.preparing += pool.preparing;
        out.growths += pool.growths;
        out.exhausted += pool.exhausted;
        out.reservedBytes += pool.reservedBytes;
        out.trimmed += pool.trimmed;
        out.peakHosts += pool.peakHosts;
        out.peakActive += pool.peakActive;
    }
    out.memoryBudgetBytes = impl_->budget->limitBytes;
    return out;
}
} // namespace liberafx::host
