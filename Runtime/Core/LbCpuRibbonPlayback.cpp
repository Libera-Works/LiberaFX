#include "LbCpuRibbonPlaybackInternal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace liberafx::topology {
namespace cpu_ribbon_playback_detail {

auto sameStream(const SpawnableCpuTopologyStream& a, const SpawnableCpuTopologyStream& b) noexcept -> bool
{
    return a.target.hostGeneration == b.target.hostGeneration &&
        a.target.scope.kind == b.target.scope.kind &&
        a.target.scope.instanceId == b.target.scope.instanceId &&
        std::memcmp(a.target.scope.containerId, b.target.scope.containerId, 16) == 0 &&
        std::memcmp(a.systemId, b.systemId, 16) == 0;
}

struct Guard final {
    explicit Guard(bool& value) noexcept : flag(value) { flag = true; }
    ~Guard() { flag = false; }
    bool& flag;
};

}

struct CpuRibbonPlayback::Impl final {
    struct Entry final {
        SpawnableCpuTopologyStream stream{};
        std::unique_ptr<CpuRibbonOwner> owner;
    };
    std::shared_ptr<SpawnableHost> host;
    std::shared_ptr<SpawnableHostPool> pool;
    // Kept alive by host/pool/prepared for the duration of this reservation.
    SpawnableHost* reservedHost = nullptr;
    // Declared before entries: scope owners are destroyed before the lease.
    liberafx::host::PlaybackHost prepared;
    SpawnableHostLease lease{};
    std::uint32_t relation = 0;
    CpuRibbonLimits initialLimits{};
    std::vector<SpawnableCpuTopologyStream> streams;
    std::vector<Entry> entries;
    std::vector<std::unique_ptr<CpuRibbonOwner>> availableOwners;
    // Per-system Trail owner banks (configureSystemTrail). A stream of a
    // listed system binds and returns only its own bank, so Trail history,
    // its scratch and minDistance are never shared across systems; every
    // other system uses the plain bank above.
    struct TrailBank final {
        std::array<std::uint8_t, 16> systemId{};
        std::vector<std::unique_ptr<CpuRibbonOwner>> available;
    };
    std::vector<TrailBank> trailBanks;
    CpuRibbonPlaybackDiagnostic diagnostic{};
    const std::thread::id ownerThread = std::this_thread::get_id();
    Result terminalResult = Result::NotReady;
    Result quarantinedHostFailure = Result::Ok;
    std::size_t liveStreamCount = 0;
    std::size_t testBarrierCommitsRemaining = 0;
    Result testBarrierFailure = Result::Ok;
    bool active = false, ready = false, terminal = false;
    bool started = false, trailEnabled = false;
    // The host operation completed, but its post-operation maintenance did
    // not. It must not be replayed as a way to retry maintenance.
    bool postOperationRecovery = false;
    bool hostStoppedByShutdown = false;
    bool terminalFromFailure = false;

    auto isOwnerThread() const noexcept -> bool
    {
        return std::this_thread::get_id() == ownerThread;
    }

    auto resolve(SpawnableHost*& out) noexcept -> Result
    {
        out = nullptr;
        if (pool)
        {
            return pool->lookup(lease, out);
        }
        out = host.get();
        return out ? Result::Ok : Result::InvalidHandle;
    }

    auto find(const SpawnableCpuTopologyStream& stream) noexcept -> Entry*
    {
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
            return cpu_ribbon_playback_detail::sameStream(entry.stream, stream);
        });
        return found == entries.end() ? nullptr : &*found;
    }

    auto bankFor(const std::uint8_t* systemId) noexcept -> std::vector<std::unique_ptr<CpuRibbonOwner>>&
    {
        for (auto& bank : trailBanks)
        {
            if (std::memcmp(bank.systemId.data(), systemId, 16) == 0)
            {
                return bank.available;
            }
        }
        return availableOwners;
    }

    auto prepareOwners(std::size_t capacity) -> Result
    {
        availableOwners.reserve(capacity);
        entries.reserve(capacity);
        while (availableOwners.size() + entries.size() < capacity)
        {
            auto owner = std::unique_ptr<CpuRibbonOwner>{};
            const auto result = CpuRibbonOwner::createPreparedForPlayback(relation, initialLimits, owner);
            if (result != Result::Ok)
            {
                return result;
            }
            availableOwners.push_back(std::move(owner));
        }
        return Result::Ok;
    }

    auto fail(Result result, bool permanent) noexcept -> Result
    {
        ready = false;
        auto value = static_cast<SpawnableHost*>(nullptr);
        const auto resolved = resolve(value);
        if (resolved == Result::Ok)
        {
            value->cpuRibbonSetPublicationBlocked(true);
        }
        if (diagnostic.firstFailure == Result::Ok)
        {
            diagnostic.firstFailure = result;
        }
        diagnostic.lastFailure = result;
        if (permanent)
        {
            terminal = true;
            terminalResult = result;
            terminalFromFailure = true;
            if (resolved == Result::Ok)
            {
                quarantinedHostFailure = CpuRibbonPlayback::quarantine(*value, result);
            }
        }
        diagnostic.terminal = terminal;
        return result;
    }

    auto observeHostFailure(Result result) noexcept -> Result
    {
        auto value = static_cast<SpawnableHost*>(nullptr);
        const auto resolved = resolve(value);
        if (resolved != Result::Ok)
        {
            return fail(resolved, true);
        }
        const auto status = CpuRibbonPlayback::maintenancePreflight(*value);
        if (status != Result::Ok && status != Result::Busy)
        {
            return fail(status, true);
        }
        return result;
    }

    auto reconcile() noexcept -> Result
    {
        started = true;
        ready = false;
        if (terminal)
        {
            diagnostic.terminal = true;
            return terminalResult;
        }
        const auto firstFailure = diagnostic.firstFailure;
        const auto lastFailure = diagnostic.lastFailure;
        const auto shutdownAttempted = diagnostic.shutdownAttempted;
        const auto firstShutdownFailure = diagnostic.firstShutdownFailure;
        const auto lastShutdownResult = diagnostic.lastShutdownResult;
        diagnostic = {};
        diagnostic.firstFailure = firstFailure;
        diagnostic.lastFailure = lastFailure;
        diagnostic.shutdownAttempted = shutdownAttempted;
        diagnostic.firstShutdownFailure = firstShutdownFailure;
        diagnostic.lastShutdownResult = lastShutdownResult;
        diagnostic.streamCapacity = streams.size();
        auto value = static_cast<SpawnableHost*>(nullptr);
        auto result = resolve(value);
        if (result != Result::Ok)
        {
            return fail(result, true);
        }
        value->cpuRibbonSetPublicationBlocked(true);
        result = CpuRibbonPlayback::maintenancePreflight(*value);
        if (result != Result::Ok)
        {
            return fail(result, result != Result::Busy);
        }
        auto written = std::size_t{};
        auto required = std::size_t{};
        result = value->cpuTopologyStreams(streams.data(), streams.size(), written, required);
        if (result == Result::InsufficientWork && required > streams.size())
        {
            diagnostic.requiredStreams = required;
            diagnostic.streamCapacityKnown = true;
            return fail(result, false);
        }
        if (result != Result::Ok)
        {
            return fail(result, result != Result::Busy);
        }
        diagnostic.requiredStreams = required;
        diagnostic.streamCapacityKnown = true;
        for (auto index = std::size_t{}; index < entries.size();)
        {
            const auto stillLive = std::any_of(streams.begin(), streams.begin() + written, [&](const auto& stream) {
                return cpu_ribbon_playback_detail::sameStream(entries[index].stream, stream);
            });
            if (stillLive)
            {
                ++index;
                continue;
            }
            const auto retired = entries[index].owner->releaseForPlayback();
            if (retired != Result::InvalidHandle && retired != Result::Ok)
            {
                return fail(retired, true);
            }
            auto& released = bankFor(entries[index].stream.systemId);
            if (released.size() >= released.capacity())
            {
                return fail(Result::InsufficientWork, true);
            }
            released.push_back(std::move(entries[index].owner));
            entries.erase(entries.begin() + index);
        }
        for (auto index = std::size_t{}; index < written; ++index)
        {
            const auto& stream = streams[index];
            auto entry = find(stream);
            if (!entry)
            {
                auto& bank = bankFor(stream.systemId);
                if (bank.empty())
                {
                    return fail(Result::InsufficientWork, false);
                }
                auto& owner = bank.back();
                result = owner->bindForPlayback(host, pool, lease, stream.target, stream.systemId);
                if (result != Result::Ok)
                {
                    diagnostic.hasStream = true;
                    diagnostic.stream = stream;
                    // Claim-table failures have not consumed a journal.
                    return fail(result, result != Result::InsufficientWork && result != Result::Busy);
                }
                entries.push_back({stream, std::move(owner)});
                bank.pop_back();
                entry = &entries.back();
            }
        }
        // Inspect every owner before draining any journal. A later shortage
        // must not turn a single reconciliation pass into a partial commit.
        auto capturesNeeded = std::size_t{};
        auto streamSlotsUsed = std::size_t{};
        auto streamSlotsCapacity = std::size_t{};
        auto streamCountsKnown = false;
        for (auto index = std::size_t{}; index < written; ++index)
        {
            const auto& stream = streams[index];
            auto* entry = find(stream);
            if (!entry)
            {
                return fail(Result::InvalidHandle, true);
            }
            auto needsCapture = false;
            auto inspection = CpuTopologyJournalInspection{};
            result = entry->owner->preflightForPlayback(needsCapture, inspection);
            if (result != Result::Ok)
            {
                diagnostic.hasStream = true;
                diagnostic.stream = stream;
                diagnostic.owner = entry->owner->capacityDiagnostic();
                const auto retryable = result == Result::Busy ||
                    (result == Result::InsufficientWork &&
                        diagnostic.owner.cause == CpuRibbonCapacityCause::OwnerCapacity &&
                        diagnostic.owner.growRetrySafe && diagnostic.owner.requiredValid);
                return fail(result, !retryable);
            }
            if (!needsCapture)
            {
                continue;
            }
            if (!inspection.streamCountsValid || inspection.streamsUsed > inspection.streamCapacity)
            {
                return fail(Result::InvalidBinary, true);
            }
            if (!streamCountsKnown)
            {
                streamSlotsUsed = inspection.streamsUsed;
                streamSlotsCapacity = inspection.streamCapacity;
                streamCountsKnown = true;
            }
            else if (streamSlotsUsed != inspection.streamsUsed ||
                     streamSlotsCapacity != inspection.streamCapacity)
            {
                return fail(Result::InvalidBinary, true);
            }
            ++capturesNeeded;
            if (capturesNeeded > streamSlotsCapacity - streamSlotsUsed)
            {
                diagnostic.hasStream = true;
                diagnostic.stream = stream;
                diagnostic.owner = entry->owner->capacityDiagnostic();
                diagnostic.owner.cause = CpuRibbonCapacityCause::HostStreamTableFull;
                diagnostic.owner.streamCountsValid = true;
                diagnostic.owner.streamsUsed = streamSlotsUsed;
                diagnostic.owner.streamCapacity = streamSlotsCapacity;
                diagnostic.owner.streamsRequired = streamSlotsCapacity;
                if (streamSlotsCapacity != (std::numeric_limits<std::size_t>::max)())
                {
                    ++diagnostic.owner.streamsRequired;
                }
                return fail(Result::InsufficientWork, true);
            }
        }
        for (auto index = std::size_t{}; index < written; ++index)
        {
            const auto& stream = streams[index];
            auto* entry = find(stream);
            if (!entry)
            {
                return fail(Result::InvalidHandle, true);
            }
            result = entry->owner->maintain();
            if (result != Result::Ok)
            {
                diagnostic.hasStream = true;
                diagnostic.stream = stream;
                diagnostic.owner = entry->owner->capacityDiagnostic();
                const auto retryable = result == Result::Busy ||
                    (result == Result::InsufficientWork &&
                        diagnostic.owner.cause == CpuRibbonCapacityCause::OwnerCapacity &&
                        diagnostic.owner.growRetrySafe && diagnostic.owner.requiredValid);
                return fail(result, !retryable);
            }
        }
        liveStreamCount = written;
        ready = true;
        value->cpuRibbonSetPublicationBlocked(false);
        return Result::Ok;
    }
};

CpuRibbonPlayback::CpuRibbonPlayback(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
CpuRibbonPlayback::~CpuRibbonPlayback()
{
    if (impl_ && impl_->reservedHost)
    {
        // Owners can abandon their coordinators during destruction. Keep
        // EffectWorld and pool reset excluded until that cleanup is complete.
        impl_->reservedHost->cpuRibbonSetPublicationBlocked(true);
        impl_->entries.clear();
        impl_->availableOwners.clear();
        impl_->trailBanks.clear();
        impl_->reservedHost->cpuRibbonSetPublicationBlocked(false);
        impl_->reservedHost->releaseCpuRibbonExecution();
        impl_->reservedHost = nullptr;
    }
}

auto CpuRibbonPlayback::maintenancePreflight(const SpawnableHost& host) noexcept -> Result
{
    return host.cpuRibbonMaintenancePreflight();
}

auto CpuRibbonPlayback::advancePreflight(const SpawnableHost& host) noexcept -> Result
{
    return host.cpuRibbonAdvancePreflight();
}

auto CpuRibbonPlayback::quarantine(SpawnableHost& host, Result reason) noexcept -> Result
{
    return host.cpuRibbonFailClosed(reason);
}

auto CpuRibbonPlayback::maintenanceBarrier(void* context, const SpawnableDebugTarget& target,
    const CpuParticleWorld& world) noexcept -> Result
{
    auto* playback = static_cast<CpuRibbonPlayback*>(context);
    if (!playback || !playback->impl_ || !playback->impl_->active ||
        !playback->impl_->isOwnerThread() || playback->impl_->terminal)
    {
        return Result::Busy;
    }
    auto& state = *playback->impl_;
    auto* host = static_cast<SpawnableHost*>(nullptr);
    auto result = state.resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    auto capturesNeeded = std::size_t{};
    auto streamsUsed = std::size_t{};
    auto streamCapacity = std::size_t{};
    auto countsKnown = false;
    // A prior barrier in the same advance may already have finalized a
    // scope. Return only provably retired owners to the fixed bank.
    for (auto index = std::size_t{}; index < state.entries.size();)
    {
        auto retired = false;
        result = host->cpuRibbonReclaimRetired(state.entries[index].stream.target, retired);
        if (result != Result::Ok)
        {
            return result;
        }
        if (!retired)
        {
            ++index;
            continue;
        }
        result = state.entries[index].owner->releaseForPlayback();
        if (result != Result::Ok && result != Result::InvalidHandle)
        {
            return result;
        }
        auto& released = state.bankFor(state.entries[index].stream.systemId);
        if (released.size() >= released.capacity())
        {
            return Result::InsufficientWork;
        }
        released.push_back(std::move(state.entries[index].owner));
        state.entries.erase(state.entries.begin() + index);
    }
    // Bind new short-lived scopes from the fixed bank before any journal
    // drain. The vector was reserved at creation/grow; never expand here.
    for (auto index = std::size_t{}; index < world.systemCount(); ++index)
    {
        auto stream = SpawnableCpuTopologyStream{};
        stream.target = target;
        result = world.systemIdAt(index, stream.systemId);
        if (result != Result::Ok)
        {
            return result;
        }
        if (state.find(stream))
        {
            continue;
        }
        auto& bank = state.bankFor(stream.systemId);
        if (bank.empty() || state.entries.size() >= state.streams.size() ||
            state.entries.size() >= state.entries.capacity())
        {
            return Result::InsufficientWork;
        }
        auto& owner = bank.back();
        result = host->cpuRibbonAuthorizeSource(owner->sourceForPlayback(), target);
        if (result != Result::Ok)
        {
            return result;
        }
        result = owner->bindForPlayback(state.host, state.pool, state.lease, target, stream.systemId);
        host->cpuRibbonClearAuthorization();
        if (result != Result::Ok)
        {
            return result;
        }
        state.entries.push_back({stream, std::move(owner)});
        bank.pop_back();
    }
    // Inspect every system and total stream-table usage before the first
    // irreversible drain. Any later failure makes the whole host terminal.
    for (auto index = std::size_t{}; index < world.systemCount(); ++index)
    {
        auto stream = SpawnableCpuTopologyStream{};
        stream.target = target;
        result = world.systemIdAt(index, stream.systemId);
        if (result != Result::Ok)
        {
            return result;
        }
        auto* entry = state.find(stream);
        if (!entry || !entry->owner->sourceForPlayback())
        {
            return Result::NotReady;
        }
        result = host->cpuRibbonAuthorizeSource(entry->owner->sourceForPlayback(), target);
        if (result != Result::Ok)
        {
            return result;
        }
        auto needsCapture = false;
        auto inspection = CpuTopologyJournalInspection{};
        result = entry->owner->preflightForPlayback(needsCapture, inspection);
        host->cpuRibbonClearAuthorization();
        if (result != Result::Ok)
        {
            state.diagnostic.hasStream = true;
            state.diagnostic.stream = stream;
            state.diagnostic.owner = entry->owner->capacityDiagnostic();
            return result;
        }
        if (!needsCapture)
        {
            continue;
        }
        if (!inspection.streamCountsValid || inspection.streamsUsed > inspection.streamCapacity)
        {
            return Result::InvalidBinary;
        }
        if (!countsKnown)
        {
            streamsUsed = inspection.streamsUsed;
            streamCapacity = inspection.streamCapacity;
            countsKnown = true;
        }
        else if (streamsUsed != inspection.streamsUsed || streamCapacity != inspection.streamCapacity)
        {
            return Result::InvalidBinary;
        }
        ++capturesNeeded;
        if (capturesNeeded > streamCapacity - streamsUsed)
        {
            return Result::InsufficientWork;
        }
    }
    for (auto index = std::size_t{}; index < world.systemCount(); ++index)
    {
        auto stream = SpawnableCpuTopologyStream{};
        stream.target = target;
        result = world.systemIdAt(index, stream.systemId);
        if (result != Result::Ok)
        {
            return result;
        }
        auto* entry = state.find(stream);
        if (!entry)
        {
            return Result::InvalidHandle;
        }
        result = host->cpuRibbonAuthorizeSource(entry->owner->sourceForPlayback(), target);
        if (result != Result::Ok)
        {
            return result;
        }
        result = entry->owner->maintain();
        host->cpuRibbonClearAuthorization();
        if (result != Result::Ok)
        {
            state.diagnostic.hasStream = true;
            state.diagnostic.stream = stream;
            state.diagnostic.owner = entry->owner->capacityDiagnostic();
            return result;
        }
        if (state.testBarrierCommitsRemaining && --state.testBarrierCommitsRemaining == 0)
        {
            const auto failure = state.testBarrierFailure;
            state.testBarrierFailure = Result::Ok;
            return failure;
        }
    }
    return Result::Ok;
}

auto CpuRibbonPlayback::create(std::shared_ptr<SpawnableHost> host, std::shared_ptr<SpawnableHostPool> pool,
    SpawnableHostLease lease, std::uint32_t relation, CpuRibbonLimits limits,
    std::size_t streamCapacity, std::unique_ptr<CpuRibbonPlayback>& out) noexcept -> Result
{
    if (out || (!host && !pool) || (host && pool))
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->host = std::move(host);
        impl->pool = std::move(pool);
        impl->lease = lease;
        impl->relation = relation;
        impl->initialLimits = limits;
        impl->streams.resize(streamCapacity);
        const auto preparedStatus = impl->prepareOwners(streamCapacity);
        if (preparedStatus != Result::Ok)
        {
            return preparedStatus;
        }
        auto value = static_cast<SpawnableHost*>(nullptr);
        const auto status = impl->resolve(value);
        if (status != Result::Ok)
        {
            return status;
        }
        auto candidate = std::unique_ptr<CpuRibbonPlayback>(new CpuRibbonPlayback(std::move(impl)));
        if (!value->reserveCpuRibbonExecution())
        {
            return Result::Busy;
        }
        candidate->impl_->reservedHost = value;
        value->cpuRibbonSetPublicationBlocked(true);
        out = std::move(candidate);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (const std::length_error&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuRibbonPlayback::createForHost(std::shared_ptr<SpawnableHost> host, std::uint32_t relation,
    CpuRibbonLimits limits, std::size_t streamCapacity, std::unique_ptr<CpuRibbonPlayback>& out) noexcept -> Result
{
    return create(std::move(host), {}, {}, relation, limits, streamCapacity, out);
}
auto CpuRibbonPlayback::createForPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
    std::unique_ptr<CpuRibbonPlayback>& out) noexcept -> Result
{
    return create({}, std::move(pool), lease, relation, limits, streamCapacity, out);
}

auto CpuRibbonPlayback::createForPreparedHost(host::PlaybackHost& prepared, std::uint32_t relation,
    CpuRibbonLimits limits, std::size_t streamCapacity, std::unique_ptr<CpuRibbonPlayback>& out) noexcept -> Result
{
    if (out || !prepared)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->relation = relation;
        impl->initialLimits = limits;
        impl->streams.resize(streamCapacity);
        const auto preparedStatus = impl->prepareOwners(streamCapacity);
        if (preparedStatus != Result::Ok)
        {
            return preparedStatus;
        }
        auto candidate = std::unique_ptr<CpuRibbonPlayback>(new CpuRibbonPlayback(std::move(impl)));
        auto* raw = prepared.get();
        const auto pool = prepared.get_deleter().pool;
        if (pool)
        {
            const auto lease = prepared.get_deleter().lease;
            auto resolved = static_cast<SpawnableHost*>(nullptr);
            const auto status = pool->lookup(lease, resolved);
            if (status != Result::Ok)
            {
                return status;
            }
            if (resolved != prepared.get())
            {
                return Result::InvalidHandle;
            }
            if (!resolved->reserveCpuRibbonExecution())
            {
                return Result::Busy;
            }
            candidate->impl_->pool = pool;
            candidate->impl_->lease = lease;
            candidate->impl_->reservedHost = resolved;
            resolved->cpuRibbonSetPublicationBlocked(true);
            candidate->impl_->prepared = std::move(prepared);
        }
        else
        {
            // This is a genuine ownership transfer, never an alias to a slot.
            if (!raw->reserveCpuRibbonExecution())
            {
                return Result::Busy;
            }
            candidate->impl_->reservedHost = raw;
            raw->cpuRibbonSetPublicationBlocked(true);
            candidate->impl_->host = std::shared_ptr<SpawnableHost>{std::move(prepared)};
        }
        out = std::move(candidate);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (const std::length_error&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuRibbonPlayback::configureTrail(std::size_t maxParticles, std::size_t maxPoints,
    double minDistance) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->started || impl_->terminal || impl_->trailEnabled || impl_->availableOwners.empty())
    {
        return Result::NotReady;
    }
    for (auto& owner : impl_->availableOwners)
    {
        const auto result = owner->configureTrail(maxParticles, maxPoints, minDistance);
        if (result != Result::Ok)
        {
            return impl_->fail(result, true);
        }
    }
    impl_->trailEnabled = true;
    return Result::Ok;
}

auto CpuRibbonPlayback::configureSystemTrail(const std::uint8_t systemId[16], std::size_t maxParticles,
    std::size_t maxPoints, double minDistance, std::size_t ownerCount) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->started || impl_->terminal || !impl_->entries.empty())
    {
        return Result::NotReady;
    }
    if (!systemId || !ownerCount || ownerCount > impl_->streams.size() ||
        impl_->trailBanks.size() >= cpuRibbonPlaybackMaxTrailSystems)
    {
        return Result::InvalidArgument;
    }
    // A global Trail (configureTrail) and per-system banks never mix.
    if (impl_->trailEnabled && impl_->trailBanks.empty())
    {
        return Result::NotReady;
    }
    for (const auto& bank : impl_->trailBanks)
    {
        if (std::memcmp(bank.systemId.data(), systemId, 16) == 0)
        {
            return Result::InvalidArgument;
        }
    }
    try
    {
        auto bank = Impl::TrailBank{};
        std::copy_n(systemId, 16, bank.systemId.begin());
        bank.available.reserve(ownerCount);
        for (auto index = std::size_t{}; index < ownerCount; ++index)
        {
            auto owner = std::unique_ptr<CpuRibbonOwner>{};
            auto result = CpuRibbonOwner::createPreparedForPlayback(impl_->relation, impl_->initialLimits, owner);
            if (result == Result::Ok)
            {
                result = owner->configureTrail(maxParticles, maxPoints, minDistance);
            }
            if (result != Result::Ok)
            {
                // Nothing of this bank was published; earlier banks remain.
                return result;
            }
            bank.available.push_back(std::move(owner));
        }
        impl_->trailBanks.reserve(cpuRibbonPlaybackMaxTrailSystems);
        impl_->trailBanks.push_back(std::move(bank));
        impl_->trailEnabled = true;
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (const std::length_error&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuRibbonPlayback::configureSpatial(double radius, std::size_t maxNeighbors,
    std::size_t budget) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->started || impl_->terminal || impl_->trailEnabled || impl_->availableOwners.empty())
    {
        return Result::NotReady;
    }
    for (auto& owner : impl_->availableOwners)
    {
        const auto result = owner->configureSpatial(radius, maxNeighbors, budget);
        if (result != Result::Ok)
        {
            return impl_->fail(result, true);
        }
    }
    impl_->trailEnabled = true;
    return Result::Ok;
}

auto CpuRibbonPlayback::configureSystemSpatial(const std::uint8_t systemId[16], double radius,
    std::size_t maxNeighbors, std::size_t budget, std::size_t ownerCount) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->started || impl_->terminal || !impl_->entries.empty())
    {
        return Result::NotReady;
    }
    if (!systemId || !ownerCount || ownerCount > impl_->streams.size() ||
        impl_->trailBanks.size() >= cpuRibbonPlaybackMaxTrailSystems)
    {
        return Result::InvalidArgument;
    }
    if (impl_->trailEnabled && impl_->trailBanks.empty())
    {
        return Result::NotReady;
    }
    for (const auto& bank : impl_->trailBanks)
    {
        if (std::memcmp(bank.systemId.data(), systemId, 16) == 0)
        {
            return Result::InvalidArgument;
        }
    }
    try
    {
        auto bank = Impl::TrailBank{};
        std::copy_n(systemId, 16, bank.systemId.begin());
        bank.available.reserve(ownerCount);
        for (auto index = std::size_t{}; index < ownerCount; ++index)
        {
            auto owner = std::unique_ptr<CpuRibbonOwner>{};
            auto result = CpuRibbonOwner::createPreparedForPlayback(impl_->relation, impl_->initialLimits, owner);
            if (result == Result::Ok)
            {
                result = owner->configureSpatial(radius, maxNeighbors, budget);
            }
            if (result != Result::Ok)
            {
                return result;
            }
            bank.available.push_back(std::move(owner));
        }
        impl_->trailBanks.reserve(cpuRibbonPlaybackMaxTrailSystems);
        impl_->trailBanks.push_back(std::move(bank));
        impl_->trailEnabled = true;
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (const std::length_error&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuRibbonPlayback::synchronize() noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    const auto result = impl_->reconcile();
    if (result == Result::Ok)
    {
        impl_->postOperationRecovery = false;
    }
    return result;
}

auto CpuRibbonPlayback::transact(CpuRibbonHostOperation operation, void* context) noexcept -> Result
{
    (void)context;
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!operation)
    {
        return Result::InvalidArgument;
    }
    return Result::NotReady;
}

auto CpuRibbonPlayback::stop() noexcept -> Result
{
    return runHostAction(HostAction::Stop, nullptr, false);
}

auto CpuRibbonPlayback::forceTerminate(const SpawnableScope& scope) noexcept -> Result
{
    return runHostAction(HostAction::ForceTerminate, &scope, false);
}

auto CpuRibbonPlayback::stopForPrivateFrame() noexcept -> Result
{
    return runHostAction(HostAction::Stop, nullptr, true);
}

auto CpuRibbonPlayback::forceForPrivateFrame(const SpawnableScope& scope) noexcept -> Result
{
    return runHostAction(HostAction::ForceTerminate, &scope, true);
}

auto CpuRibbonPlayback::requestNaturalEndForPrivateFrame() noexcept -> Result
{
    return runHostAction(HostAction::NaturalEnd, nullptr, true);
}

auto CpuRibbonPlayback::runHostAction(HostAction action, const SpawnableScope* scope,
    bool terminalOnPostFailure) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal)
    {
        return impl_->terminalResult;
    }
    if (impl_->postOperationRecovery)
    {
        return Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto value = static_cast<SpawnableHost*>(nullptr);
    auto result = impl_->resolve(value);
    if (result != Result::Ok)
    {
        return impl_->fail(result, true);
    }
    result = advancePreflight(*value);
    if (result != Result::Ok)
    {
        return impl_->fail(result, result != Result::Busy);
    }
    result = impl_->reconcile();
    if (result != Result::Ok)
    {
        return result;
    }
    impl_->ready = false;
    value->cpuRibbonSetPublicationBlocked(true);
    try
    {
        if (action == HostAction::Stop)
        {
            result = value->cpuRibbonStop();
        }
        else if (action == HostAction::NaturalEnd)
        {
            result = value->cpuRibbonRequestNaturalEnd();
        }
        else
        {
            result = value->cpuRibbonForceTerminate(*scope);
        }
    }
    catch (const std::bad_alloc&)
    {
        return impl_->fail(Result::InsufficientWork, true);
    }
    catch (...)
    {
        return impl_->fail(Result::NotReady, true);
    }
    if (result != Result::Ok)
    {
        return impl_->fail(result, true);
    }
    result = impl_->reconcile();
    if (result != Result::Ok && terminalOnPostFailure)
    {
        return impl_->fail(result, true);
    }
    impl_->postOperationRecovery = result != Result::Ok && !impl_->terminal;
    return result;
}

auto CpuRibbonPlayback::advance(double at, double delta) noexcept -> Result
{
    return advanceFrameInternal(at, delta, {}, false);
}

auto CpuRibbonPlayback::advanceWithInputs(double at, double delta, const CpuRibbonFrameInputs& inputs) noexcept -> Result
{
    return advanceFrameInternal(at, delta, inputs, true);
}

auto CpuRibbonPlayback::advanceFrameInternal(double at, double delta, const CpuRibbonFrameInputs& inputs,
    bool terminalOnPostFailure) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal)
    {
        return impl_->terminalResult;
    }
    if (impl_->postOperationRecovery)
    {
        return Result::NotReady;
    }
    if (inputs.propertyCount > 64 || (inputs.propertyCount && !inputs.properties) ||
        (inputs.hasTimeScale && (!std::isfinite(inputs.timeScale) ||
            inputs.timeScale < 0 || inputs.timeScale > 1000000)))
    {
        return Result::InvalidArgument;
    }
    for (auto index = std::size_t{}; index < inputs.propertyCount; ++index)
    {
        const auto& input = inputs.properties[index];
        if (!input.name[0] || std::find(input.name.begin(), input.name.end(), '\0') == input.name.end() ||
            input.width == 0 || input.width > input.values.size())
        {
            return Result::InvalidArgument;
        }
        for (auto lane = std::size_t{}; lane < input.width; ++lane)
        {
            if (!std::isfinite(input.values[lane]))
            {
                return Result::NonFinite;
            }
        }
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto value = static_cast<SpawnableHost*>(nullptr);
    auto result = impl_->resolve(value);
    if (result != Result::Ok)
    {
        return impl_->fail(result, true);
    }
    result = advancePreflight(*value);
    if (result != Result::Ok)
    {
        return impl_->fail(result, result != Result::Busy);
    }
    result = impl_->reconcile();
    if (result != Result::Ok)
    {
        return result;
    }
    impl_->ready = false;
    value->cpuRibbonSetPublicationBlocked(true);
    try
    {
        if (inputs.hasTimeScale)
        {
            result = value->cpuRibbonSetTimeScale(inputs.timeScale);
            if (result != Result::Ok)
            {
                return impl_->fail(result, true);
            }
        }
        for (auto index = std::size_t{}; index < inputs.propertyCount; ++index)
        {
            const auto& input = inputs.properties[index];
            result = value->setGamePropertyImpl(input.name.data(), input.values.data(), input.width);
            if (result != Result::Ok)
            {
                return impl_->fail(result, true);
            }
        }
        if (inputs.hasQuality)
        {
            result = value->setHostQualityImpl(inputs.quality);
            if (result != Result::Ok)
            {
                return impl_->fail(result, true);
            }
        }
        result = value->cpuRibbonAdvance(at, delta, &CpuRibbonPlayback::maintenanceBarrier, this);
    }
    catch (const std::bad_alloc&)
    {
        return impl_->fail(Result::InsufficientWork, true);
    }
    catch (...)
    {
        return impl_->fail(Result::NotReady, true);
    }
    if (result != Result::Ok)
    {
        return impl_->fail(result, true);
    }
    result = impl_->reconcile();
    if (result != Result::Ok && terminalOnPostFailure)
    {
        return impl_->fail(result, true);
    }
    impl_->postOperationRecovery = result != Result::Ok && !impl_->terminal;
    return result;
}

auto CpuRibbonPlayback::shutdown() noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    if (impl_->hostStoppedByShutdown && !impl_->reservedHost && impl_->entries.empty())
    {
        return Result::Ok;
    }
    impl_->ready = false;
    if (!impl_->terminal)
    {
        impl_->terminalResult = Result::NotReady;
    }
    impl_->terminal = true;
    impl_->diagnostic.terminal = true;
    impl_->diagnostic.shutdownAttempted = true;
    const auto finish = [&](Result status) {
        impl_->diagnostic.lastShutdownResult = status;
        if (status != Result::Ok && impl_->diagnostic.firstShutdownFailure == Result::Ok)
        {
            impl_->diagnostic.firstShutdownFailure = status;
        }
        return status;
    };
    auto value = static_cast<SpawnableHost*>(nullptr);
    auto result = impl_->resolve(value);
    if (result != Result::Ok)
    {
        return finish(result);
    }
    value->cpuRibbonSetPublicationBlocked(true);
    if (impl_->postOperationRecovery && !impl_->terminalFromFailure)
    {
        impl_->terminalFromFailure = true;
        impl_->terminalResult = impl_->diagnostic.lastFailure == Result::Ok
            ? Result::NotReady : impl_->diagnostic.lastFailure;
        impl_->quarantinedHostFailure = quarantine(*value, impl_->terminalResult);
    }
    if (!impl_->hostStoppedByShutdown)
    {
        auto stopped = false;
        result = value->cpuRibbonCleanupStopped(stopped);
        if (result != Result::Ok)
        {
            return finish(result);
        }
        if (!stopped)
        {
            try
            {
                result = value->cpuRibbonStop();
            }
            catch (const std::bad_alloc&)
            {
                return finish(Result::InsufficientWork);
            }
            catch (...)
            {
                return finish(Result::NotReady);
            }
            if (result != Result::Ok)
            {
                if (!impl_->terminalFromFailure)
                {
                    return finish(result);
                }
                impl_->quarantinedHostFailure = quarantine(*value, impl_->terminalResult);
            }
        }
        impl_->hostStoppedByShutdown = true;
    }
    while (!impl_->entries.empty())
    {
        result = impl_->entries.back().owner->releaseForPlayback();
        if (result != Result::Ok && result != Result::InvalidHandle &&
            (impl_->quarantinedHostFailure == Result::Ok || result != impl_->quarantinedHostFailure))
        {
            return finish(result);
        }
        impl_->entries.pop_back();
    }
    if (impl_->reservedHost)
    {
        if (!impl_->terminalFromFailure)
        {
            impl_->reservedHost->cpuRibbonSetPublicationBlocked(false);
        }
        impl_->reservedHost->releaseCpuRibbonExecution();
        impl_->reservedHost = nullptr;
    }
    return finish(Result::Ok);
}

auto CpuRibbonPlayback::rootValue(const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept
    -> Result
{
    auto* host = static_cast<SpawnableHost*>(nullptr);
    const auto result = readableHost(host);
    if (result != Result::Ok)
    {
        return result;
    }
    return host->rootValue(nodeId, out, width);
}

auto CpuRibbonPlayback::childValue(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
    const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept -> Result
{
    auto* host = static_cast<SpawnableHost*>(nullptr);
    const auto result = readableHost(host);
    if (result != Result::Ok)
    {
        return result;
    }
    return host->childValue(containerId, instanceId, nodeId, out, width);
}

auto CpuRibbonPlayback::scopeEmissionEnd(const SpawnableScope& scope, double& endTime) noexcept -> Result
{
    auto* host = static_cast<SpawnableHost*>(nullptr);
    const auto result = readableHost(host);
    if (result != Result::Ok)
    {
        return result;
    }
    return host->scopeEmissionEnd(scope, endTime);
}

auto CpuRibbonPlayback::readableHost(SpawnableHost*& host) noexcept -> Result
{
    host = nullptr;
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal || !impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    return impl_->resolve(host);
}

auto CpuRibbonPlayback::timeSnapshot(EffectTimeSnapshot& time, bool& rootFinished) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal || !impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto* host = static_cast<SpawnableHost*>(nullptr);
    const auto result = impl_->resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    if (host->hasCpuParticleEvents())
    {
        // The private Component path does not expose CPU particle event
        // delivery. Do not silently drop authored events.
        return Result::UnsupportedBinary;
    }
    time = host->timeSnapshot();
    rootFinished = host->rootFinished();
    return Result::Ok;
}

auto CpuRibbonPlayback::popEvent(SpawnableHostEvent& out, bool& available) noexcept -> Result
{
    out = {};
    available = false;
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal && (impl_->terminalFromFailure || !impl_->hostStoppedByShutdown))
    {
        return impl_->terminalResult;
    }
    if (!impl_->terminal && !impl_->ready)
    {
        return Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto status = impl_->resolve(host);
    if (status != Result::Ok)
    {
        return impl_->fail(status, true);
    }
    const auto health = maintenancePreflight(*host);
    if (health != Result::Ok &&
        !(health == Result::QueueRejected && impl_->terminal && impl_->hostStoppedByShutdown))
    {
        return impl_->fail(health, health != Result::Busy);
    }
    available = host->popEvent(out);
    return Result::Ok;
}

auto CpuRibbonPlayback::popGameIoEvent(NamedIoEvent& out, bool& available) noexcept -> Result
{
    out = {};
    available = false;
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal && (impl_->terminalFromFailure || !impl_->hostStoppedByShutdown))
    {
        return impl_->terminalResult;
    }
    if (!impl_->terminal && !impl_->ready)
    {
        return Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto status = impl_->resolve(host);
    if (status != Result::Ok)
    {
        return impl_->fail(status, true);
    }
    const auto health = maintenancePreflight(*host);
    if (health != Result::Ok &&
        !(health == Result::QueueRejected && impl_->terminal && impl_->hostStoppedByShutdown))
    {
        return impl_->fail(health, health != Result::Busy);
    }
    available = host->popGameIoEvent(out);
    return Result::Ok;
}

auto CpuRibbonPlayback::copyStreams(SpawnableCpuTopologyStream* output, std::size_t capacity,
    std::size_t& written, std::size_t& required) noexcept -> Result
{
    written = 0;
    required = 0;
    if (&written == &required || (capacity && !output))
    {
        return Result::InvalidArgument;
    }
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    required = impl_->liveStreamCount;
    if (capacity < required)
    {
        return Result::InsufficientWork;
    }
    if (required)
    {
        std::copy_n(impl_->streams.begin(), required, output);
    }
    written = required;
    return Result::Ok;
}

auto CpuRibbonPlayback::growStreams(std::size_t capacity) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal)
    {
        return impl_->terminalResult;
    }
    if (impl_->trailEnabled)
    {
        return Result::UnsupportedBinary;
    }
    if (capacity < impl_->streams.size())
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto streams = std::vector<SpawnableCpuTopologyStream>(capacity);
        auto additional = std::vector<std::unique_ptr<CpuRibbonOwner>>{};
        additional.reserve(capacity - impl_->streams.size());
        for (auto index = impl_->streams.size(); index < capacity; ++index)
        {
            auto owner = std::unique_ptr<CpuRibbonOwner>{};
            const auto result = CpuRibbonOwner::createPreparedForPlayback(
                impl_->relation, impl_->initialLimits, owner);
            if (result != Result::Ok)
            {
                return result;
            }
            additional.push_back(std::move(owner));
        }
        impl_->entries.reserve(capacity);
        impl_->availableOwners.reserve(capacity);
        for (auto& owner : additional)
        {
            impl_->availableOwners.push_back(std::move(owner));
        }
        impl_->streams.swap(streams);
        impl_->ready = false;
        if (impl_->reservedHost)
        {
            impl_->reservedHost->cpuRibbonSetPublicationBlocked(true);
        }
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (const std::length_error&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuRibbonPlayback::growOwner(const SpawnableCpuTopologyStream& stream, CpuRibbonLimits limits) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal)
    {
        return impl_->terminalResult;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    return entry ? entry->owner->grow(limits) : Result::InvalidHandle;
}

auto CpuRibbonPlayback::ownerDiagnostic(const SpawnableCpuTopologyStream& stream,
    CpuRibbonCapacityDiagnostic& out) noexcept -> Result
{
    out = {};
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal)
    {
        return impl_->terminalResult;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    if (!entry)
    {
        return Result::InvalidHandle;
    }
    out = entry->owner->capacityDiagnostic();
    return Result::Ok;
}

auto CpuRibbonPlayback::update(const SpawnableCpuTopologyStream& stream, double widthScale,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    const auto result = entry ? entry->owner->update(widthScale, options, mode) : Result::InvalidHandle;
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::update(const SpawnableCpuTopologyStream& stream, double widthScale,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    const auto result = entry ? entry->owner->update(widthScale, options, mode, profile, sampling) : Result::InvalidHandle;
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::update(const SpawnableCpuTopologyStream& stream, double widthScale,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    const auto result = entry
        ? entry->owner->update(widthScale, options, mode, profile, sampling, wave)
        : Result::InvalidHandle;
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::retryGeometry(const SpawnableCpuTopologyStream& stream) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    const auto result = entry ? entry->owner->retryGeometry() : Result::InvalidHandle;
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::visit(const SpawnableCpuTopologyStream& stream,
    CpuRibbonVisitor visitor, void* context) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    const auto result = entry ? entry->owner->visit(visitor, context) : Result::InvalidHandle;
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::visitChain(const SpawnableCpuTopologyStream& stream,
    CpuTopologyChainVisitor visitor, void* context) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    const auto result = entry ? entry->owner->visitChain(visitor, context) : Result::InvalidHandle;
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::visitSharedFrame(const SpawnableCpuTopologyStream& stream,
    CpuRibbonSharedFrameVisitor visitor, void* context) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (!visitor)
    {
        return Result::InvalidArgument;
    }
    if (!impl_->ready)
    {
        return impl_->terminal ? impl_->terminalResult : Result::NotReady;
    }
    auto guard = cpu_ribbon_playback_detail::Guard{impl_->active};
    auto entry = impl_->find(stream);
    if (!entry)
    {
        return Result::InvalidHandle;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    auto result = impl_->resolve(host);
    if (result != Result::Ok)
    {
        return impl_->observeHostFailure(result);
    }
    struct Context final {
        const SpawnableHost* host;
        CpuRibbonSharedFrameVisitor visitor;
        void* context;
    };
    auto state = Context{host, visitor, context};
    const auto invoke = [](void* opaque, const CpuTopologyChainFrame& frame) noexcept -> Result {
        const auto& value = *static_cast<Context*>(opaque);
        return value.visitor(value.context, *value.host, frame);
    };
    result = entry->owner->visitChain(invoke, &state);
    return impl_->observeHostFailure(result);
}

auto CpuRibbonPlayback::diagnostic() const noexcept -> CpuRibbonPlaybackDiagnostic
{
    if (!impl_->isOwnerThread())
    {
        auto value = CpuRibbonPlaybackDiagnostic{};
        value.lastFailure = Result::Busy;
        return value;
    }
    return impl_->diagnostic;
}

auto CpuRibbonPlayback::failBarrierAfterCommitsForTesting(std::size_t commits, Result failure) noexcept -> Result
{
    if (!impl_->isOwnerThread() || impl_->active)
    {
        return Result::Busy;
    }
    if (impl_->terminal)
    {
        return impl_->terminalResult;
    }
    if (!commits || failure == Result::Ok)
    {
        return Result::InvalidArgument;
    }
    impl_->testBarrierCommitsRemaining = commits;
    impl_->testBarrierFailure = failure;
    return Result::Ok;
}
}
