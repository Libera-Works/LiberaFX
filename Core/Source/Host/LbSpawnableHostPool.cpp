#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace liberafx {
using namespace spawnable_host_detail;

bool SpawnableHost::reserveEffectWorldExecution() noexcept
{
    auto expected = Impl::ExecutionReservation::None;
    return impl_->executionReservation.compare_exchange_strong(expected, Impl::ExecutionReservation::EffectWorld,
        std::memory_order_acq_rel, std::memory_order_acquire);
}
void SpawnableHost::releaseEffectWorldExecution() noexcept
{
    impl_->executionReservation.store(Impl::ExecutionReservation::None, std::memory_order_release);
}
bool SpawnableHost::supportsPoolReuse() const noexcept
{
    return impl_->callbackReuseSafe;
}
bool SpawnableHost::supportsWorkerExecution() const noexcept
{
    return supportsSharedExecution() && impl_->callbackWorkerSafe;
}
bool SpawnableHost::supportsSharedExecution() const noexcept
{
    if (impl_->operationActive || impl_->executionDebugAttached)
    {
        return false;
    }
    if (!impl_->instanceDebugAttached) return true; // #394: asked for each effect in every frame
    for (const auto &state : impl_->templates)
    {
        for (const auto &instance : state->instances)
        {
            if (instance.executionDebugAttached)
            {
                return false;
            }
        }
    }
    return true;
}
bool SpawnableHost::supportsParallelPreparation() const noexcept
{
    return impl_->callbackPreparationSafe;
}
double SpawnableHost::measuredAdvanceSeconds() const noexcept { return impl_->measuredAdvanceSeconds; }
std::uint64_t SpawnableHost::costWeight() const noexcept { return impl_->packageData.costWeight; }
void SpawnableHost::setCostTiming(bool on)
{
    impl_->costTiming = on ? std::make_unique<cost_timing::Totals>() : nullptr;
}
SpawnableCostTiming SpawnableHost::costTiming() const noexcept
{
    auto out = SpawnableCostTiming{};
    if (const auto* totals = impl_->costTiming.get())
    {
        using cost_timing::Section;
        out.particlesNs = totals->sectionNs[static_cast<std::size_t>(Section::Particles)];
        out.childrenNs = totals->sectionNs[static_cast<std::size_t>(Section::Children)];
        out.fieldTopologyNs = totals->sectionNs[static_cast<std::size_t>(Section::FieldTopology)];
        using cost_timing::Part;
        out.worldFieldsNs = totals->partNs[static_cast<std::size_t>(Part::WorldFields)];
        out.lingeringWindNs = totals->partNs[static_cast<std::size_t>(Part::LingeringWind)];
        out.simulationFieldsNs = totals->partNs[static_cast<std::size_t>(Part::SimulationFields)];
        out.totalNs = totals->totalNs;
        out.frames = totals->frames;
    }
    return out;
}
cost_timing::Totals* SpawnableHost::costTimingSink() const noexcept { return impl_->costTiming.get(); }
double SpawnableHost::lastAdvanceSeconds() const noexcept { return impl_->lastAdvanceSeconds; }
void SpawnableHost::recordAdvanceSeconds(double seconds) noexcept
{
    // EWMA with weight 1/4: follows a change of cost within a few frames, ignores a single slow frame.
    impl_->lastAdvanceSeconds = seconds;
    impl_->measuredAdvanceSeconds =
        impl_->measuredAdvanceSeconds < 0 ? seconds : impl_->measuredAdvanceSeconds * 0.75 + seconds * 0.25;
}
std::size_t SpawnableHost::simulationWorkEstimate() const noexcept
{
    auto work = std::max<std::size_t>(1, impl_->parentProgram.nodeCount()) +
                (impl_->cpuParticles
                     ? (impl_->started ? impl_->cpuParticles->activeCount() : impl_->cpuParticles->reservedCapacity())
                     : 0);
    for (const auto &state : impl_->templates)
    {
        work += state->program.nodeCount() * state->instances.size();
        for (const auto &instance : state->instances)
        {
            if (instance.cpuParticles)
            {
                work += instance.cpuParticles->activeCount();
            }
        }
    }
    return work;
}
// #145: what the last user handed this host (its Field sources, Owner Matrix, curve edits, Point Set meshes and the
// Field frame it advanced alone with) goes, so a reused host starts as a fresh one. Between frames only: a source
// removed here is no different from one the engine removes with tagCount 0.
Result SpawnableHost::Impl::resetUserInputsForPoolReuse() noexcept
{
    auto& host = *this;
    host.rootCurveOverrides.items.clear();
    host.rootCurveOverrides.views.clear();
    host.disconnectGpuSources();
    for (const auto& entry : host.gpuSystems) host.graphicsMemory->release(entry.bytes); // a share that the last user still holds goes by itself
    host.gpuSystems.clear();
    host.gpuFieldSources.clear();
    host.fluidFieldSources.clear();
    host.particleFieldSources.clear();
    host.ownerMatrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    host.stepOwnerMatrix = host.passedOwner = host.ownerMatrix; // #283, #437
    host.ownerCorrectionActive = false;
    // #233: a reused host is a new instance for the budget (new serial, Run, the package's priority).
    host.budgetPriorityOverridden = false;
    host.budgetPriorityOverride = 0;
    host.budgetReport = {};
    host.budgetEpoch.reset();
    host.budgetEpochSeen = 0;
    host.origin = host.originRest = {};
    host.originFixed = false;
    (void)host.publishOrigin();
    host.selfFieldFrame.reset();
    host.selfLinger.reset();
    host.warmWind = false;
    host.boneSlots.clear(); // #165
    host.boneOwner = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    host.boneOwnerJumped = false;
    host.ownerJumped = host.ownerRested = host.gpuRested = host.resumed = false;
    host.rootGpuBirthTracks.clear();
    host.gpuBirthRows.clear();
    host.pointSetAssetsAt = Impl::kLbPointSetAssetSeconds;
    host.toldPointSetAssets = false;
    if (!host.pointSetMeshes->sets.empty() || !host.pointSetMeshes->textures.empty())
    {
        try
        {
            // A new, empty set with a newer revision: CPU worlds that built from the old one rebuild.
            auto empty = std::make_shared<PointSetMeshes>();
            empty->revision = host.pointSetMeshes->revision + 1;
            empty->textureRevision = host.pointSetMeshes->textureRevision + 1;
            host.pointSetMeshes = std::move(empty);
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    }
    return Result::Ok;
}

Result SpawnableHost::resetForPoolReuse() noexcept
{
    auto& host=*impl_;
    auto reservation = Impl::DirectReservation{host.executionReservation};
    if (!reservation.acquired)
    {
        return Result::Busy;
    }
    if (host.operationActive) return Result::Busy;
    if (!supportsPoolReuse()) return Result::UnsupportedBinary;
    auto operation=OwnerOperation(host.operationActive);
    endPlay(host.endReason());
    host.play.id=PlayRecord::nextId(); host.play.sender=0; host.play.senders=0;
    host.play.ownerHidden=host.play.paused=false;
    // #289: a released instance forgets its creation tags, hidden / frozen and Stop Signal, and leaves the effect world.
    host.resetGameState();
    if (host.effectWorld) host.effectWorld->forgetInstance(this);
    auto generation=std::uint64_t{};
    auto status=nextHostGeneration(generation);
    if (status!=Result::Ok) return status;
    for (auto &state : host.templates)
    {
        status = state->pool->resetForPoolReuse();
        if (status != Result::Ok)
        {
            return status;
        }
        for (auto &instance : state->instances)
        {
            status = host.recycleCpuWorld(*state, instance);
            if (status != Result::Ok)
            {
                return status;
            }
        }
        state->instances.clear();
        if (!state->data->cpuPrograms.empty() && state->idleCpuWorlds.size() != state->preparedCpuWorlds)
        {
            return Result::InsufficientWork;
        }
        // #145: the last user's parameter and curve edits for children spawned later.
        state->parameterOverrides.clear();
        if (auto none = std::shared_ptr<float[]>{}; state->program.sharesConstants()) state->program.takeConstants(none);
        state->curveOverrides.items.clear();
        state->curveOverrides.views.clear();
    }
    status = host.resetUserInputsForPoolReuse();
    if (status != Result::Ok) { host.failure = status; return status; }
    // The lifecycle detaches borrowed deferred storage before reinitialization.
    host.lifecycle.reset();
    status=host.rootInstance->setDebugHooks({});
    if (status==Result::Ok) status=host.rootInstance->setProfiling({});
    if (status==Result::Ok) status=host.rootInstance->setSignalObserver(nullptr,nullptr);
    if (status==Result::Ok) status=host.rootInstance->initialize(host.parentProgram,
        static_cast<double*>(host.rootWork.data),(host.parentProgram.workBytes()+7)/8,
        static_cast<double*>(host.rootDefaults.data),host.parentProgram.parameterValueCount());
    if (status!=Result::Ok) { host.failure=status; return status; }
    // Match fresh work values without overwriting initialized custom state.
    const auto numericBytes=host.parentProgram.valueBytes();
    if (numericBytes) std::memset(host.rootWork.data,0,numericBytes);
    status=host.rootInstance->enableForceRequests();
    if (status==Result::Ok && host.cpuParticles) status=host.cpuParticles->resetForPoolReuse();
    host.setSeeds(host.packageData.seed,host.packageData.seed); // #416: the last user's seed does not stay
    if (status==Result::Ok && host.gameIo) status=host.gameIo->resetBindings();
    if (status!=Result::Ok) { host.failure=status; return status; }
    host.lifecycle.emplace(*host.rootInstance,host.gameIo.get(),host.lifecycleStorage);
    host.eventHead=host.eventCount=host.pendingForceEventHead=0; host.askedToRead=host.readSinceAsked=false; host.refusedSeconds=0;
    host.childGameEvents.clear();
    for (auto &state : host.templates) std::fill(state->sentSignals.begin(), state->sentSignals.end(), 0);
    if (auto *properties = host.signalProperties()) { properties->clear(); host.clearOrigins(); }
    host.pendingForceEvents.clear();
    host.scheduledRoutes.clear();
    host.time=-1; host.rootScope={}; host.frameDelta=0;
    host.realElapsed=host.effectElapsed=host.realFrameDelta=0; host.realTicks=host.effectTicks=0; host.timeScale=host.tickScale=1; host.scaledRealTicks=host.scaledEffectTicks=0; host.fixedInputTicks=host.fixedPendingTicks=host.fixedDroppedTicks=0; host.fixedInputDelta=0; host.fixedStarted=false; host.warmedTicks=0; host.warmSteps=false; host.clearFixedSteps();
    host.renderInterpolation=kLbRenderInterpolationDefault; // #250: the next user starts from the default
    host.signalValueLimit=host.options.valuedSignalFiringsPerFrame; host.toldFluidLeftOut=host.toldDecalsLeftOut=false;
    host.coordinateBasis={}; host.quality={}; host.qualityPublished=false; host.retiredDrops={}; host.resetStatistics();
    host.nextToken=host.nextScopeTag=1; host.currentOwnerTag=0;
    host.activeCpuParticles=nullptr;
    host.started=host.pendingPump=false;
    host.failure=Result::Ok;
    host.debugGeneration=generation;
    host.executionDebugAttached=false;
    return Result::Ok;
}

// #153: the pool starts with options.capacity hosts and grows in chunks (see LbSpawnableHostPool.h).
namespace host_pool_detail {
// #259: one piece of work on the game's background function (Threads::background), never a thread of our own.
// start() returns false when nobody took it: the caller does that work itself.
struct BackgroundJob final {
    std::mutex mutex;
    std::condition_variable done;
    bool pending = false;
    void (*work)(void*) noexcept = nullptr;
    void* argument = nullptr;
    static void run(void* context, std::uint32_t) noexcept
    {
        auto& job = *static_cast<BackgroundJob*>(context);
        job.work(job.argument);
        auto lock = std::lock_guard<std::mutex>(job.mutex);
        job.pending = false;
        job.done.notify_all(); // under the lock: the waiter cannot destroy the job before this returns
    }
    bool start(const Threads& threads, void (*w)(void*) noexcept, void* a) noexcept
    {
        work = w; argument = a;
        { auto lock = std::lock_guard<std::mutex>(mutex); pending = true; }
        if (runInBackground(threads, &run, this)) return true;
        auto lock = std::lock_guard<std::mutex>(mutex); pending = false;
        return false;
    }
    bool busy() noexcept { auto lock = std::lock_guard<std::mutex>(mutex); return pending; }
    void wait() noexcept { auto lock = std::unique_lock<std::mutex>(mutex); done.wait(lock, [&] { return !pending; }); }
};
// The tasks preparing hosts: each lane pulls the next index.
struct Preparation final {
    const void* pool = nullptr;
    Result (*prepareOne)(const void* pool, std::unique_ptr<SpawnableHost>& out) noexcept = nullptr;
    std::vector<std::unique_ptr<SpawnableHost>>* out = nullptr;
    std::size_t count = 0;
    std::atomic<std::size_t> cursor{0};
    std::atomic<Result> failure{Result::Ok};
    static void lane(void* context, std::uint32_t) noexcept
    {
        auto& self = *static_cast<Preparation*>(context);
        while (self.failure.load(std::memory_order_relaxed) == Result::Ok) {
            const auto index = self.cursor.fetch_add(1, std::memory_order_relaxed);
            if (index >= self.count) break;
            const auto result = self.prepareOne(self.pool, (*self.out)[index]);
            if (result != Result::Ok) {
                auto expected = Result::Ok;
                self.failure.compare_exchange_strong(expected, result, std::memory_order_relaxed);
            }
        }
    }
};
} // namespace host_pool_detail
using namespace host_pool_detail;

struct SpawnableHostPool::Impl final {
    struct Slot final {
        std::unique_ptr<SpawnableHost> host;
        std::uint64_t generation=0, bytes=0;
        bool active=false, quarantined=false;
    };
    std::vector<Slot> slots;
    std::vector<std::uint32_t> free;
    std::vector<std::uint32_t> vacant; // #153: slots trim emptied; growth fills them before adding new ones
    std::size_t active=0, workers=1, maximum=0, chunk=0, growths=0, exhausted=0;
    std::size_t trimmed=0, peakHosts=0, peakActive=0;
    std::chrono::steady_clock::time_point lastBusy=std::chrono::steady_clock::now();
    std::uint64_t bytesPerHost=0, reservedBytes=0;
    bool parallelPreparation=true, growthFailed=false;
    std::thread::id owner=std::this_thread::get_id();
    std::shared_ptr<const host::EffectPlan> plan;
    SpawnableHostPoolOptions options;
    std::vector<CustomNodeDescriptor> registry;
    // Background growth: a job prepares `staging` hosts into `staged`; the owner adopts them once it is done.
    BackgroundJob grower;
    bool growing = false;
    std::vector<std::unique_ptr<SpawnableHost>> staged;
    Result stagedResult=Result::Ok;
    std::size_t staging=0;
    // #153: trim hands freed hosts to this job so their memory is returned off the owner thread.
    BackgroundJob reaper;
    std::vector<std::unique_ptr<SpawnableHost>> retiring;
    ~Impl() {
        grower.wait();
        reaper.wait();
        if (options.sharedBudget) options.sharedBudget->reservedBytes.fetch_sub(reservedBytes);
    }
    void account(std::uint64_t added, std::uint64_t removed) noexcept {
        reservedBytes+=added; reservedBytes-=removed;
        if (options.sharedBudget) {
            options.sharedBudget->reservedBytes.fetch_add(added);
            options.sharedBudget->reservedBytes.fetch_sub(removed);
        }
    }
    static std::uint64_t left(std::uint64_t limit, std::uint64_t used) noexcept { return used<limit ? limit-used : 0; }

    std::size_t prepared() const noexcept { return slots.size()-vacant.size(); }
    // Hosts the limits still allow beyond those prepared and being prepared.
    std::size_t room() const noexcept {
        const auto held=prepared()+staging;
        auto count=held<maximum ? maximum-held : 0;
        const auto pending=staging*bytesPerHost;
        if (options.memoryBudgetBytes && bytesPerHost)
            count=std::min<std::size_t>(count,static_cast<std::size_t>(
                left(options.memoryBudgetBytes,reservedBytes+pending)/bytesPerHost));
        if (options.sharedBudget && options.sharedBudget->limitBytes && bytesPerHost)
            count=std::min<std::size_t>(count,static_cast<std::size_t>(
                left(options.sharedBudget->limitBytes,options.sharedBudget->reservedBytes.load()+pending)/bytesPerHost));
        return count;
    }
    Result prepareOne(std::unique_ptr<SpawnableHost>& out) const noexcept {
        try {
            auto result=SpawnableHost::create(plan,options.host,registry.data(),registry.size(),out);
            if (result==Result::Ok) result=out->prepareForPoolReuse();
            if (result!=Result::Ok) out.reset();
            return result;
        } catch (const std::bad_alloc&) { out.reset(); return Result::InsufficientWork; }
        catch (...) { out.reset(); return Result::NotReady; }
    }
    // Prepares `count` hosts on up to `lanes` lanes of the game's parallel-for (the caller included; 1 = this thread).
    // Hosts made before a failure stay.
    Result prepareHosts(std::size_t count, std::size_t lanes, std::vector<std::unique_ptr<SpawnableHost>>& out) const noexcept {
        try { out.clear(); out.resize(count); }
        catch (...) { return Result::InsufficientWork; }
        auto preparation=Preparation{};
        preparation.pool=this; preparation.out=&out; preparation.count=count;
        preparation.prepareOne=[](const void* pool, std::unique_ptr<SpawnableHost>& host) noexcept {
            return static_cast<const Impl*>(pool)->prepareOne(host);
        };
        const auto tasks=static_cast<std::uint32_t>(std::max<std::size_t>(1,std::min(lanes,count)));
        parallelFor(tasks>1 ? options.threads : Threads{},tasks,&Preparation::lane,&preparation);
        out.erase(std::remove(out.begin(),out.end(),nullptr),out.end());
        return preparation.failure.load();
    }
    // Takes prepared hosts into the pool. Allocates (slots and the free list grow).
    Result adopt(std::vector<std::unique_ptr<SpawnableHost>>& hosts) noexcept {
        const auto fresh=hosts.size()>vacant.size() ? hosts.size()-vacant.size() : 0;
        try {
            slots.reserve(slots.size()+fresh);
            free.reserve(slots.capacity());
        } catch (...) { return Result::InsufficientWork; }
        auto placed=std::vector<std::uint32_t>{};
        try { placed.reserve(hosts.size()); } catch (...) { return Result::InsufficientWork; }
        for (auto& host : hosts) {
            host->impl_->retainForPool=true;
            auto slot=Slot{};
            slot.bytes=host->reservedBytes();
            slot.host=std::move(host);
            account(slot.bytes,0);
            if (!vacant.empty()) {
                // A reused slot keeps counting generations, so an old lease on it stays invalid.
                const auto index=vacant.back(); vacant.pop_back();
                slot.generation=slots[index].generation;
                slots[index]=std::move(slot);
                placed.push_back(index);
            } else {
                slots.push_back(std::move(slot));
                placed.push_back(static_cast<std::uint32_t>(slots.size()-1));
            }
        }
        // The free list is a stack: the first new host is handed out first.
        for (auto index=placed.size();index>0;--index) free.push_back(placed[index-1]);
        hosts.clear();
        peakHosts=std::max(peakHosts,prepared());
        return Result::Ok;
    }
    // #153: frees idle (and quarantined) hosts, the longest-idle first, until `target` stay prepared.
    Result trimTo(std::size_t target) noexcept {
        finishBackgroundGrowth(true);
        target=std::max(target,active);
        if (prepared()<=target) return Result::Ok;
        try {
            reaper.wait();
            retiring.clear();
            retiring.reserve(prepared()-target);
            vacant.reserve(slots.size());
            auto drop=[&](std::uint32_t index) {
                auto& slot=slots[index];
                account(0,slot.bytes);
                retiring.push_back(std::move(slot.host));
                slot.bytes=0; slot.quarantined=false;
                vacant.push_back(index);
                ++trimmed;
            };
            for (auto index=std::uint32_t{0};index<slots.size() && prepared()>target;++index)
                if (slots[index].host && slots[index].quarantined) drop(index);
            // The bottom of the free stack was returned longest ago.
            auto kept=std::size_t{0};
            while (kept<free.size() && prepared()>target) {
                drop(free[kept]);
                ++kept;
            }
            free.erase(free.begin(),free.begin()+static_cast<std::ptrdiff_t>(kept));
        } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
        growthFailed=false;
        if (!retiring.empty() &&
            !reaper.start(options.threads,[](void* pool) noexcept { static_cast<Impl*>(pool)->retiring.clear(); },this))
            retiring.clear(); // no background function: free them here
        return Result::Ok;
    }
    void finishBackgroundGrowth(bool wait) noexcept {
        if (!growing || (!wait && grower.busy())) return;
        grower.wait();
        growing=false;
        staging=0;
        if (!staged.empty()) { ++growths; (void)adopt(staged); }
        if (stagedResult!=Result::Ok) growthFailed=true;
        staged.clear();
    }
    void startBackgroundGrowth() noexcept {
        if (!parallelPreparation || growthFailed || growing || !options.threads.background ||
            free.size()>=std::max<std::size_t>(1,chunk/4))
            return;
        const auto count=std::min(chunk,room());
        if (!count) return;
        staging=count;
        growing=grower.start(options.threads,[](void* argument) noexcept {
            auto& pool=*static_cast<Impl*>(argument);
            pool.stagedResult=pool.prepareHosts(pool.staging,1,pool.staged);
        },this);
        if (!growing) staging=0; // not taken: the next acquire that finds no host free grows on this thread
    }
    // Owner-thread growth by up to `count` hosts. Ok when at least one host was added.
    Result growNow(std::size_t count) noexcept {
        count=std::min(count,room());
        if (!count) return Result::InsufficientWork;
        auto hosts=std::vector<std::unique_ptr<SpawnableHost>>{};
        const auto result=prepareHosts(count,parallelPreparation ? workers : 1,hosts);
        if (hosts.empty()) { growthFailed=true; return result==Result::Ok ? Result::InsufficientWork : result; }
        ++growths;
        return adopt(hosts);
    }
};
SpawnableHostPool::SpawnableHostPool(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
SpawnableHostPool::~SpawnableHostPool()=default;

Result SpawnableHostPool::create(const SpawnablePackage& package, const SpawnableHostPoolOptions& options,
    std::unique_ptr<SpawnableHostPool>& out) noexcept
{
    out.reset();
    try { return create(std::make_shared<const host::EffectPlan>(package),options,out); }
    catch (...) { return Result::InsufficientWork; }
}
Result SpawnableHostPool::create(std::shared_ptr<const host::EffectPlan> plan, const SpawnableHostPoolOptions& options,
    std::unique_ptr<SpawnableHostPool>& out) noexcept
{
    out.reset();
    if (!plan || !options.capacity || options.capacity>kLbMaxPreparedHosts || options.maximumCapacity>kLbMaxPreparedHosts ||
        options.growthChunk>kLbMaxPreparedHosts || !options.preparationWorkers || options.preparationWorkers>kLbMaxPreparationWorkers)
        return Result::InvalidArgument;
    if (options.registryCount && !options.registry)
    {
        return Result::InvalidArgument;
    }
    try {
        auto impl=std::make_unique<Impl>();
        impl->plan=std::move(plan);
        impl->options=options;
        if (options.registryCount) impl->registry.assign(options.registry,options.registry+options.registryCount);
        impl->options.registry=nullptr; impl->options.registryCount=0;
        impl->maximum=std::max(options.capacity,options.maximumCapacity);
        impl->chunk=options.growthChunk ? options.growthChunk : options.capacity;
        auto first=std::unique_ptr<SpawnableHost>{};
        auto status=SpawnableHost::create(impl->plan,options.host,impl->registry.data(),impl->registry.size(),first);
        if (status!=Result::Ok) return status;
        if (!first->supportsPoolReuse()) return Result::UnsupportedBinary;
        status=first->prepareForPoolReuse();
        if (status!=Result::Ok) return status;
        impl->bytesPerHost=std::max<std::uint64_t>(1,first->reservedBytes());
        impl->parallelPreparation=first->supportsParallelPreparation();
        // #259: lanes of the game's parallel-for; without one, preparation runs on this thread.
        const auto lanes=options.threads.parallel() ? static_cast<std::size_t>(options.threads.lanes) : 1;
        impl->workers=std::min({options.capacity,options.preparationWorkers,lanes});
        if (!impl->parallelPreparation) impl->workers=1;
        // The budget caps the initial reservation too; not even one host fitting is a failure.
        auto capacity=std::min(options.capacity,impl->room());
        if (!capacity) return Result::InsufficientWork;
        auto hosts=std::vector<std::unique_ptr<SpawnableHost>>{};
        status=impl->prepareHosts(capacity-1,impl->workers,hosts);
        if (status!=Result::Ok) return status;
        hosts.insert(hosts.begin(),std::move(first));
        status=impl->adopt(hosts);
        if (status!=Result::Ok) return status;
        out.reset(new SpawnableHostPool(std::move(impl)));
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    catch (...) { return Result::NotReady; }
}
Result SpawnableHostPool::acquire(SpawnableHostLease& lease, SpawnableHost*& host) noexcept
{
    lease={}; host=nullptr;
    auto& pool=*impl_;
    if (pool.owner!=std::this_thread::get_id()) return Result::Busy;
    pool.finishBackgroundGrowth(false);
    if (pool.free.empty()) pool.finishBackgroundGrowth(true);
    if (pool.free.empty() && (pool.growthFailed || pool.growNow(pool.chunk)!=Result::Ok || pool.free.empty())) {
        ++pool.exhausted;
        return Result::InsufficientWork;
    }
    const auto index=pool.free.back();
    auto& slot=pool.slots[index];
    pool.free.pop_back(); slot.active=true; ++pool.active;
    pool.peakActive=std::max(pool.peakActive,pool.active);
    if (pool.active>pool.options.capacity) pool.lastBusy=std::chrono::steady_clock::now();
    slot.generation=slot.host->debugGeneration();
    lease={index,slot.generation}; host=slot.host.get();
    pool.startBackgroundGrowth();
    return Result::Ok;
}
Result SpawnableHostPool::lookup(const SpawnableHostLease& lease, SpawnableHost*& host) const noexcept
{
    host=nullptr;
    if (impl_->owner!=std::this_thread::get_id()) return Result::Busy;
    if (!lease.generation || lease.slot>=impl_->slots.size()) return Result::InvalidHandle;
    const auto& slot=impl_->slots[lease.slot];
    if (!slot.active || slot.generation!=lease.generation || slot.quarantined) return Result::InvalidHandle;
    host=slot.host.get(); return Result::Ok;
}
Result SpawnableHostPool::release(const SpawnableHostLease& lease) noexcept
{
    SpawnableHost* host=nullptr;
    auto status=lookup(lease,host);
    if (status!=Result::Ok) return status;
    status=host->resetForPoolReuse();
    if (status==Result::Busy) return status;
    auto& slot=impl_->slots[lease.slot];
    slot.active=false; --impl_->active;
    if (impl_->active>=impl_->options.capacity) impl_->lastBusy=std::chrono::steady_clock::now();
    // Idle CPU worlds a playback added stay with the host: re-measure it.
    const auto bytes=host->reservedBytes();
    impl_->account(bytes,slot.bytes); slot.bytes=bytes;
    if (status==Result::Ok) impl_->free.push_back(lease.slot);
    else slot.quarantined=true;
    impl_->finishBackgroundGrowth(false);
    return status;
}
Result SpawnableHostPool::reserve(std::size_t count) noexcept
{
    auto& pool=*impl_;
    if (pool.owner!=std::this_thread::get_id()) return Result::Busy;
    pool.finishBackgroundGrowth(true);
    if (count<=pool.prepared()) return Result::Ok;
    if (pool.growNow(count-pool.prepared())!=Result::Ok) return Result::InsufficientWork;
    return pool.prepared()>=count ? Result::Ok : Result::InsufficientWork;
}
Result SpawnableHostPool::trim(std::size_t keep) noexcept
{
    auto& pool=*impl_;
    if (pool.owner!=std::this_thread::get_id()) return Result::Busy;
    return pool.trimTo(keep ? keep : pool.options.capacity);
}
Result SpawnableHostPool::trimIfIdle(double idleSeconds) noexcept
{
    auto& pool=*impl_;
    if (pool.owner!=std::this_thread::get_id()) return Result::Busy;
    if (!(idleSeconds>0) || pool.prepared()<=pool.options.capacity || pool.active>pool.options.capacity)
        return Result::Ok;
    const auto idle=std::chrono::duration<double>(std::chrono::steady_clock::now()-pool.lastBusy).count();
    if (idle<idleSeconds) return Result::Ok;
    return pool.trimTo(pool.options.capacity);
}
SpawnableHostPoolStats SpawnableHostPool::stats() const noexcept
{
    const auto& pool=*impl_;
    auto out=SpawnableHostPoolStats{};
    out.capacity=pool.prepared(); out.active=pool.active; out.available=pool.free.size();
    out.preparationWorkers=pool.workers; out.maximumCapacity=pool.maximum; out.growths=pool.growths;
    out.exhausted=pool.exhausted; out.preparing=pool.staging; out.bytesPerHost=pool.bytesPerHost;
    out.reservedBytes=pool.reservedBytes; out.memoryBudgetBytes=pool.options.memoryBudgetBytes;
    out.trimmed=pool.trimmed; out.peakHosts=pool.peakHosts; out.peakActive=pool.peakActive;
    return out;
}
}
