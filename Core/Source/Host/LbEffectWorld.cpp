#include "liberafx/engine/Host/LbEffectWorld.h"
#include "LbCostTiming.h"
#include "LbGlobalGameIoInternal.h"
#include "LbSpawnableHostInternal.h"
#include "../Fields/LbWorldField.h"
#include "../Math/LbDeterministicMath.h"
#include "../PointSets/LbSharedPointSetsInternal.h"
#include "LbEffectWorldBudget.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <new>
#include <optional>
#include <thread>
#include <vector>

namespace liberafx
{
struct EffectWorld::Impl final
{
    EffectWorldOptions options;
    struct Tags final // the sources keep the table; without the world nothing comes in any more
    {
        const std::shared_ptr<gpu::Readbacks> table = std::make_shared<gpu::Readbacks>();
        ~Tags() { table->close(); }
    } readbacks;
    std::thread::id owner = std::this_thread::get_id();
    bool active = false;
    std::size_t count = 0, rotation = 0, lastEffects = 0, lastExecutingLanes = 0;
    std::size_t lastParallel = 0, lastBig = 0, lastOwner = 0;
    double lastSeconds[3]{};
    std::atomic<std::size_t> cursor{0};
    EffectFrame *frames = nullptr;
    struct Scheduled
    {
        std::size_t index = 0, rank = 0;
        double cost = 0; // seconds (measured, weight x secondsPerWeight or work x secondsPerWork), or weight/work units
    };
    // #251 §6a/§6b: seconds per work-estimate unit and per compiled-weight unit, learned from measured effects (EWMA);
    // 0 until one (with a weight, for the second) is measured.
    double secondsPerWork = 0, secondsPerWeight = 0;
    std::vector<Scheduled> order;
    std::vector<SpawnableHost *> unique;
    std::vector<std::size_t> ownerIndices, bigIndices;
    std::vector<std::uint8_t> resting; // #290: by frame, no simulation in this advance
    // World Field (#82 W2): start-of-frame snapshot of every instance.
    world_field::Frame fieldFrame;
    double fieldSeconds = 0; // the length of its frame
    // W7a: shapes the engine registered, in world space (canonical).
    struct ExternalEntry final
    {
        world_field::TagList tags;
        std::vector<std::uintptr_t> ignored; // #100: effect instances (host addresses) that never see it
        world_field::External shape;
    };
    std::map<std::uint64_t, ExternalEntry> externals;
    // #175: the engine's scene depth in world space (canonical, absolute), and its copy in Field space (at F).
    scene_depth::Image sceneDepth, sceneDepthFrame;
    // §4.6: the shared wind grid that published Fields with Linger write into.
    world_field::LingerGrid linger{1.0};
    // #144 stage 5: the World Field origin F (effect coordinates, double): set by the engine, or the first effect's
    // origin at the first advance. Each effect crosses into the Field space with O - F.
    std::array<double, 3> fieldOrigin{};
    bool fieldOriginSet = false;
    std::uint64_t scene = 0; // setScene
    // #201: the shared Point Sets publishers put here, gathered for the readers before each advance.
    shared_points::Registry sharedPoints;
    std::vector<NameId> publishedAttributes; // of one setSharedPoints; kept, so that a game that calls it each frame takes no memory
    effect_world_budget::State budget; // #233
    // #289: every host this world advanced and that is still alive (game-tag operations); reserved to maximumEffects.
    std::vector<SpawnableHost *> instances;
    std::unique_ptr<GlobalGameIoReader> globals; // #290
    std::optional<bool> rehearses; // #579: as its first effect; the game and a rehearsal never share a world
    std::size_t madeFor = 0; // the maximumEffects of create
    void makeRoom(std::size_t effects)
    {
        order.resize(effects);
        unique.resize(effects);
        ownerIndices.resize(effects);
        bigIndices.resize(effects);
        resting.resize(effects);
        instances.reserve(effects);
    }
    void consume() noexcept
    {
        for (;;)
        {
            const auto task = cursor.fetch_add(1, std::memory_order_relaxed);
            if (task >= count)
            {
                return;
            }
            auto &frame = frames[order[task].index];
            const auto start = std::chrono::steady_clock::now();
            try
            {
                frame.result = frame.host->advanceForEffectWorld(frame.time, frame.delta, frame.flags);
            }
            catch (...)
            {
                frame.result = Result::NotReady;
            }
            frame.host->recordAdvanceSeconds(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        }
    }
    // #251: one task of the parallel phase; every task pulls the next effect (longest first) until none is left.
    static void task(void *context, std::uint32_t) noexcept { static_cast<Impl *>(context)->consume(); }
};
EffectWorld::EffectWorld(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl))
{
}
EffectWorld::~EffectWorld()
{
    if (impl_) impl_->globals.reset(); // while its hosts are there
    if (impl_)
        for (auto *host : impl_->instances) host->linkEffectWorld(nullptr);
}
Result EffectWorld::create(const EffectWorldOptions &options, std::unique_ptr<EffectWorld> &out) noexcept
{
    out.reset();
    if (!options.maximumEffects || options.maximumEffects > kLbMaxWorldEffects || options.threads.lanes == 0 ||
        options.threads.lanes > kLbMaxThreadLanes)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->options = options;
        impl->madeFor = options.maximumEffects;
        impl->makeRoom(options.maximumEffects);
        out.reset(new EffectWorld(std::move(impl)));
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
Result EffectWorld::advance(EffectFrame *frames, std::size_t count, double worldDelta) noexcept
{
    auto &impl = *impl_;
    if (impl.owner != std::this_thread::get_id() || impl.active)
    {
        return Result::Busy;
    }
    if ((!frames && count) || count > impl.options.maximumEffects || !std::isfinite(worldDelta) || worldDelta < 0)
    {
        return Result::InvalidArgument;
    }
    auto anyFlags = std::uint32_t{}; // #290: 0 is the ordinary world, which pays nothing for the flags below
    for (auto i = std::size_t{}; i < count; ++i)
    {
        // A held effect's time and delta, and an all-steps effect's time, are not read.
        const auto flags = frames[i].flags;
        anyFlags |= flags;
        if (!frames[i].host ||
            (flags != kLbFrameHold && (!std::isfinite(frames[i].delta) || frames[i].delta < 0)) ||
            (flags == 0 ? !std::isfinite(frames[i].time) || frames[i].time < 0
                        : flags != kLbFrameAllSteps && flags != kLbFrameHold))
        {
            return Result::InvalidArgument;
        }
        if (frames[i].host->impl_->options.rehearsal != impl.rehearses.value_or(frames[0].host->impl_->options.rehearsal))
            return Result::InvalidArgument;
        impl.unique[i] = frames[i].host;
    }
    if (count) impl.rehearses = frames[0].host->impl_->options.rehearsal;
    std::sort(impl.unique.begin(), impl.unique.begin() + count, std::less<SpawnableHost *>{});
    for (auto i = std::size_t{1}; i < count; ++i)
    {
        if (impl.unique[i] == impl.unique[i - 1])
        {
            return Result::InvalidArgument;
        }
    }
    // Reserve all hosts before inspecting or scheduling any of them. The
    // private CPU Ribbon playback holds the mutually exclusive reservation
    // for its lifetime, and cannot be created while these jobs are joined.
    struct Reservations final
    {
        std::vector<SpawnableHost *>& hosts;
        std::size_t count = 0;
        ~Reservations()
        {
            for (auto index = std::size_t{}; index < count; ++index)
            {
                hosts[index]->releaseEffectWorldExecution();
            }
        }
    };
    auto reservations = Reservations{impl.unique};
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (!impl.unique[i]->reserveEffectWorldExecution())
        {
            return Result::Busy;
        }
        ++reservations.count;
        if (!impl.unique[i]->supportsSharedExecution())
        {
            return Result::Busy;
        }
    }
    // #289: the world keeps every host it advances for game-tag operations (no allocation within maximumEffects).
    for (auto i = std::size_t{}; i < count; ++i)
    {
        auto *host = impl.unique[i];
        if (host->linkedEffectWorld() == this) continue;
        if (auto *other = host->linkedEffectWorld()) other->forgetInstance(host);
        try
        {
            impl.instances.push_back(host);
            host->linkEffectWorld(this);
            if (impl.globals && GlobalGameIoReader::hasGlobals(*host)) impl.globals->join(*host);
            else if (auto *ports = host->globalPorts()) ports->apart = false;
        }
        catch (...)
        {
        }
    }
    // #290: effects that do not simulate in this advance, held or refused, still publish their Fields. Decided before
    // anything runs, so that a refused frame changes nothing in its effect.
    auto anyResting = false;
    for (auto i = std::size_t{}; anyFlags && i < count; ++i)
    {
        auto &frame = frames[i];
        auto rests = frame.flags == kLbFrameHold;
        if (rests) frame.result = frame.host->holdForEffectWorld();
        if (frame.flags == kLbFrameAllSteps)
        {
            const auto accepted = frame.host->checkAdvanceBy(frame.delta);
            rests = accepted != Result::Ok;
            if (rests) frame.result = accepted;
        }
        impl.resting[i] = rests ? 1 : 0;
        anyResting |= rests;
    }
    // #290: the game's global values and Signals, as if it had given them to each effect just before this advance.
    // Effects that rest take none.
    if (impl.globals)
    {
        impl.active = true;
        try
        {
            impl.globals->begin(impl.unique.data(), count, impl.options.threads, anyResting ? frames : nullptr, impl.resting.data());
        }
        catch (...)
        {
            impl.active = false;
            return Result::InsufficientWork;
        }
        impl.active = false;
    }
    impl.lastEffects = count;
    impl.lastExecutingLanes = 0;
    if (!count)
    {
        (void)passTime(worldDelta);
        return Result::Ok;
    }
    // Capture every instance before any of them runs, then bind consumers.
    // Hosts only read the frame while they execute, so worker order is irrelevant.
    struct FieldBinding final
    {
        EffectFrame *frames;
        std::size_t count;
        const std::uint8_t *resting; // null: none
        ~FieldBinding()
        {
            for (auto index = std::size_t{}; index < count; ++index)
                if (!resting || !resting[index]) frames[index].host->bindWorldFields(nullptr);
        }
    };
    try
    {
        impl.fieldFrame.clear();
        if (!impl.fieldOriginSet)
        {
            (void)frames[0].host->origin(impl.fieldOrigin.data());
            impl.fieldOriginSet = true;
        }
        impl.fieldFrame.setOrigin(impl.fieldOrigin);
        // Engine shapes are kept in absolute effect coordinates and enter the Field space at F.
        for (const auto &[id, entry] : impl.externals)
        {
            auto shape = entry.shape;
            for (auto axis = 0; axis < 3; ++axis) shape.center[axis] -= impl.fieldOrigin[axis];
            impl.fieldFrame.addExternal(entry.tags, shape);
        }
        impl.fieldFrame.setSceneDepth(nullptr);
        if (impl.sceneDepth.valid())
        {
            auto &image = impl.sceneDepthFrame;
            image.viewToWorld = impl.sceneDepth.viewToWorld;
            for (auto axis = 0; axis < 3; ++axis) image.viewToWorld[axis * 4 + 3] -= impl.fieldOrigin[axis];
            if (world_field::invert(image.viewToWorld, image.worldToView))
            {
                image.p00 = impl.sceneDepth.p00;
                image.p11 = impl.sceneDepth.p11;
                image.width = impl.sceneDepth.width;
                image.height = impl.sceneDepth.height;
                image.depth.assign(impl.sceneDepth.depth.begin(), impl.sceneDepth.depth.end());
                impl.fieldFrame.setSceneDepth(&image);
            }
        }
        // #201: each reading effect gets its shared Point Sets as they were published before this advance.
        impl.sharedPoints.beginAdvance();
        for (auto i = std::size_t{}; i < count; ++i)
        {
            if (anyResting && impl.resting[i]) continue; // reads nothing this frame
            auto *host = frames[i].host;
            // #271: a timed host's share of the shared work counts as its Field/Topology.
            const auto cost = cost_timing::SharedWork{host->costTimingSink()};
            for (const auto &read : host->sharedPointReads())
            {
                if (!read.key) continue; // refused: two reads with one number (LbSharedName.h)
                double origin[3] = {};
                (void)host->origin(origin);
                const auto key = pointSetSharedKey(read.key);
                const auto current = host->sharedPointSet(key);
                auto built = std::shared_ptr<const point_set::PointSet>{};
                if (impl.sharedPoints.build(host, read, origin, current, built) == Result::Ok && built && built != current)
                    host->publishSharedPointSet(key, std::move(built));
            }
        }
        impl.sharedPoints.endAdvance();
        auto timedHosts = std::uint64_t{};
        // #298: only a timed host with World Fields counts their parts.
        const auto countsFields = [](const SpawnableHost &host) {
            return host.costTimingSink() != nullptr && host.usesWorldFields();
        };
        for (auto i = std::size_t{}; i < count; ++i)
        {
            const auto cost = cost_timing::SharedWork{frames[i].host->costTimingSink()};
            const auto part = cost_timing::PartScope{cost_timing::Part::WorldFields, countsFields(*frames[i].host)};
            frames[i].host->captureWorldFields(impl.fieldFrame, anyResting);
            if (frames[i].host->costTimingSink()) ++timedHosts;
        }
        const auto settleStart = timedHosts ? cost_timing::now() : 0;
        for (auto i = std::size_t{}; i < count; ++i) frames[i].host->handOverWarmWind(impl.linger, impl.fieldFrame);
        impl.fieldFrame.settle(&impl.linger, worldDelta);
        impl.fieldSeconds = worldDelta;
        if (timedHosts)
        {
            // The settle is shared: each timed host counts an equal share.
            const auto share = (cost_timing::now() - settleStart) / timedHosts;
            for (auto i = std::size_t{}; i < count; ++i)
                if (auto *sink = frames[i].host->costTimingSink())
                    cost_timing::addSharedWind(*sink, share, frames[i].host->usesWorldFields());
        }
        for (auto i = std::size_t{}; i < count; ++i)
        {
            if (anyResting && impl.resting[i]) continue; // #290: a bind steps its Simulation Fields
            // #298: a host's bindings are its own (its Simulation Fields step here).
            const auto cost = cost_timing::SharedWork{frames[i].host->costTimingSink()};
            const auto part = cost_timing::PartScope{cost_timing::Part::WorldFields, countsFields(*frames[i].host)};
            frames[i].host->bindWorldFields(&impl.fieldFrame);
        }
    }
    catch (const std::bad_alloc &)
    {
        for (auto i = std::size_t{}; i < count; ++i) frames[i].host->bindWorldFields(nullptr);
        return Result::InsufficientWork;
    }
    auto fieldBinding = FieldBinding{frames, count, anyResting ? impl.resting.data() : nullptr};
    // #233: the budget states are inputs of this advance (taken before any host runs; quality-lod.md §8.3).
    if (const auto budget = effect_world_budget::decide(impl.budget, frames, count); budget != Result::Ok) return budget;
    impl.active = true;
    impl.frames = frames;
    impl.cursor.store(0, std::memory_order_relaxed);
    impl.rotation %= count;
    // #251 (thread-provider.md §4): three phases, each one flat parallel-for or a loop on this thread, never nested.
    // 1. small worker-safe effects, one task each of one parallel-for, longest first (equal costs rotate each frame);
    // 2. big worker-safe effects one at a time here, the threads as their systems' lanes;
    // 3. owner-affine effects here, in frame order, with lanes as in 2.
    const auto &threads = impl.options.threads;
    const auto lanes = threads.parallel() ? threads.lanes : 1u;
    // Each worker-safe effect's cost (§6a): its measured advance time (EWMA) when the world has one, otherwise its work
    // estimate in the same unit (x seconds per work unit, learned from measured effects). Only the order uses it.
    const auto schedule = impl.options.schedule;
    // Before anything is measured (and always with Static) the compiled weight (§6b) orders effects that have one.
    const auto adaptive = schedule == EffectSchedule::Adaptive;
    const auto perWork = adaptive && impl.secondsPerWork > 0 ? impl.secondsPerWork : 0.0;
    const auto perWeight = adaptive ? impl.secondsPerWeight : 0.0;
    const auto costOf = [&](const SpawnableHost &host, std::size_t work) {
        const auto weight = static_cast<double>(host.costWeight());
        if (perWork <= 0) return weight > 0 ? weight : static_cast<double>(work);
        const auto measured = host.measuredAdvanceSeconds();
        if (measured >= 0) return measured;
        return weight > 0 && perWeight > 0 ? weight * perWeight : static_cast<double>(work) * perWork;
    };
    auto totalWork = std::size_t{};
    auto safeCost = 0.0;
    auto workerCount = std::size_t{}, ownerCount = std::size_t{}, bigCount = std::size_t{};
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (anyResting && impl.resting[i]) continue; // its result is set
        if (!frames[i].host->supportsWorkerExecution())
        {
            impl.ownerIndices[ownerCount++] = i;
            continue;
        }
        const auto work = frames[i].host->simulationWorkEstimate();
        totalWork += work;
        impl.order[workerCount] = {i, (i + count - impl.rotation) % count, costOf(*frames[i].host, work)};
        safeCost += impl.order[workerCount++].cost;
    }
    // Big: at least bigEffectWork (in the cost's unit) AND more than one lane's share of the frame. Such an effect
    // would leave the other lanes idle at the end of the parallel phase, so it runs alone with every lane; many effects
    // of similar size all stay in the parallel phase (one per lane beats lanes inside each).
    const auto bigCost = static_cast<double>(impl.options.bigEffectWork) * (perWork > 0 ? perWork : 1.0);
    auto kept = std::size_t{};
    for (auto slot = std::size_t{}; slot < workerCount; ++slot)
    {
        const auto entry = impl.order[slot];
        if (lanes > 1 && entry.cost >= bigCost && entry.cost * lanes > safeCost)
        {
            impl.bigIndices[bigCount++] = entry.index;
            continue;
        }
        impl.order[kept++] = entry;
    }
    workerCount = kept;
    impl.count = workerCount;
    const auto parallel = lanes > 1 && workerCount > 1 && totalWork >= impl.options.minimumParallelWork;
    using Clock = std::chrono::steady_clock;
    const auto seconds = [](Clock::time_point from, Clock::time_point to) { return std::chrono::duration<double>(to - from).count(); };
    const auto phaseStart = Clock::now();
    if (parallel)
    {
        // Longest first (LPT) with dynamic claiming; equal costs rotate each frame. None: frame order.
        if (schedule != EffectSchedule::None)
            std::sort(impl.order.begin(), impl.order.begin() + workerCount, [](const auto &left, const auto &right)
                      { return left.cost != right.cost ? left.cost > right.cost : left.rank < right.rank; });
        parallelFor(threads, static_cast<std::uint32_t>(std::min<std::size_t>(lanes, workerCount)), Impl::task, &impl);
    }
    else
    {
        impl.consume();
    }
    const auto bigStart = Clock::now();
    for (auto index = std::size_t{}; index < bigCount; ++index)
    {
        auto &frame = frames[impl.bigIndices[index]];
        const auto start = Clock::now();
        try
        {
            frame.result = frame.host->advanceForEffectWorld(frame.time, frame.delta, frame.flags, threads);
        }
        catch (...)
        {
            frame.result = Result::NotReady;
        }
        frame.host->recordAdvanceSeconds(seconds(start, Clock::now()));
    }
    // §6a: what a work unit cost this frame, over every worker-safe effect (EWMA), to place effects not measured yet.
    if (totalWork > 0)
    {
        auto measured = 0.0, weighted = 0.0, weight = 0.0;
        for (auto i = std::size_t{}; i < count; ++i)
        {
            const auto &host = *frames[i].host;
            if (!host.supportsWorkerExecution() || (anyResting && impl.resting[i])) continue;
            const auto last = std::max(0.0, host.lastAdvanceSeconds());
            measured += last;
            if (host.costWeight() == 0) continue;
            weighted += last;
            weight += static_cast<double>(host.costWeight());
        }
        const auto sample = measured / static_cast<double>(totalWork);
        impl.secondsPerWork = impl.secondsPerWork > 0 ? impl.secondsPerWork * 0.75 + sample * 0.25 : sample;
        if (weight > 0)
        {
            const auto perUnit = weighted / weight;
            impl.secondsPerWeight = impl.secondsPerWeight > 0 ? impl.secondsPerWeight * 0.75 + perUnit * 0.25 : perUnit;
        }
    }
    const auto ownerStart = Clock::now();
    impl.lastSeconds[0] = seconds(phaseStart, bigStart);
    impl.lastSeconds[1] = seconds(bigStart, ownerStart);
    impl.lastParallel = parallel ? workerCount : 0;
    impl.lastBig = bigCount;
    impl.lastOwner = ownerCount;
    impl.lastExecutingLanes = parallel || bigCount ? lanes : 1;
    // Unknown/owner-affine callbacks never overlap workers, including callbacks
    // in a different host sharing their external context. Preserve owner order.
    for (auto index = std::size_t{}; index < ownerCount; ++index)
    {
        auto &frame = frames[impl.ownerIndices[index]];
        try
        {
            frame.result = frame.host->advanceForEffectWorld(frame.time, frame.delta, frame.flags, threads);
        }
        catch (...)
        {
            frame.result = Result::NotReady;
        }
    }
    if (impl.globals)
    {
        try
        {
            impl.globals->end(frames, count);
        }
        catch (...)
        {
        }
    }
    impl.lastSeconds[2] = seconds(ownerStart, Clock::now());
    ++impl.rotation;
    impl.frames = nullptr;
    impl.count = 0;
    impl.active = false;
    return Result::Ok;
}
auto EffectWorld::readbacks() const noexcept -> const std::shared_ptr<gpu::Readbacks>& { return impl_->readbacks.table; }
EffectWorldStats EffectWorld::stats() const noexcept
{
    auto stats = EffectWorldStats{};
    stats.maximumEffects = impl_->options.maximumEffects;
    stats.workers = impl_->options.threads.parallel() ? impl_->options.threads.lanes : 1;
    stats.lastEffects = impl_->lastEffects;
    stats.lastExecutingLanes = impl_->lastExecutingLanes;
    stats.lastParallelEffects = impl_->lastParallel;
    stats.lastBigEffects = impl_->lastBig;
    stats.lastOwnerEffects = impl_->lastOwner;
    stats.lastParallelSeconds = impl_->lastSeconds[0];
    stats.lastBigSeconds = impl_->lastSeconds[1];
    stats.lastOwnerSeconds = impl_->lastSeconds[2];
    return stats;
}
} // namespace liberafx

namespace liberafx
{
namespace effect_world_detail
{
// The numbers of the tags of a call by text.
struct TagNumbers final
{
    std::array<NameId, 64> ids;
    std::size_t count = 0;
    bool read(const char *const *tags, std::size_t size) noexcept
    {
        if (size > ids.size() || (size && !tags)) return false;
        for (count = 0; count < size; ++count)
        {
            if (!tags[count] || !*tags[count]) return false;
            ids[count] = sharedName(tags[count]);
        }
        return true;
    }
    SharedNames names() const noexcept { return {ids.data(), count}; }
};
bool validTags(SharedNames tags) noexcept { return tags.count <= 64 && (!tags.count || tags.data); }
bool toCanonical(const CoordinateBasis &basis, SpatialValueKind kind, const double in[3], double out[3]) noexcept
{
    return convertCoordinates(basis, kind, false, in, 3, out) == Result::Ok && std::isfinite(out[0]) && std::isfinite(out[1]) &&
           std::isfinite(out[2]);
}
void toHost(const CoordinateBasis &basis, SpatialValueKind kind, const double in[3], double out[3]) noexcept
{
    if (convertCoordinates(basis, kind, true, in, 3, out) != Result::Ok) out[0] = out[1] = out[2] = 0;
}
} // namespace effect_world_detail
using namespace effect_world_detail;

Result EffectWorld::setSceneDepth(const SceneDepthImage &image, const CoordinateBasis &basis) noexcept
{
    try
    {
        if (!validCoordinateBasis(basis)) return Result::InvalidArgument;
        auto &out = impl_->sceneDepth;
        if (image.width == 0 || image.height == 0)
        {
            out.width = out.height = 0;
            out.depth.clear();
            return Result::Ok;
        }
        if (image.width > kLbMaxSceneDepthSide || image.height > kLbMaxSceneDepthSide || !image.depth ||
            !(image.p00 * image.p11 > 0) || !std::isfinite(image.p00) || !std::isfinite(image.p11))
            return Result::InvalidArgument;
        const auto count = std::size_t{image.width} * image.height;
        for (auto index = std::size_t{}; index < count; ++index)
            if (!std::isfinite(image.depth[index]) || image.depth[index] < 0) return Result::InvalidArgument;
        // The view space is the camera's (x right, y up, z forward) in metres: its axes turn into canonical
        // directions, its origin into a canonical position.
        auto viewToWorld = world_field::kLbIdentity;
        for (auto column = 0; column < 4; ++column)
        {
            const double host[3] = {image.cameraTransform[column], image.cameraTransform[4 + column], image.cameraTransform[8 + column]};
            double canonical[3]{};
            if (!toCanonical(basis, column == 3 ? SpatialValueKind::Position : SpatialValueKind::Direction, host, canonical))
                return Result::InvalidArgument;
            for (auto row = 0; row < 3; ++row) viewToWorld[row * 4 + column] = canonical[row];
        }
        auto worldToView = world_field::kLbIdentity;
        if (!world_field::invert(viewToWorld, worldToView)) return Result::InvalidArgument;
        out.viewToWorld = viewToWorld;
        out.worldToView = worldToView;
        // Without perspective they count in the view's width, which is in metres from here on.
        const auto perMetre = image.p00 < 0 ? basis.unitsPerMetre : 1.0;
        out.p00 = image.p00 * perMetre;
        out.p11 = image.p11 * perMetre;
        out.width = image.width;
        out.height = image.height;
        out.depth.resize(count);
        for (auto index = std::size_t{}; index < count; ++index)
            out.depth[index] = static_cast<float>(image.depth[index] / basis.unitsPerMetre);
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
}

Result EffectWorld::setExternalShape(std::uint64_t id, const char *const *tags, std::size_t tagCount, const ExternalFieldShape &shape,
                                     const CoordinateBasis &basis) noexcept
{
    auto numbers = TagNumbers{};
    if (!numbers.read(tags, tagCount)) return Result::InvalidArgument;
    return setExternalShape(id, numbers.names(), shape, basis);
}

Result EffectWorld::setExternalShape(std::uint64_t id, SharedNames tags, const ExternalFieldShape &shape,
                                     const CoordinateBasis &basis) noexcept
{
    try
    {
        if (!validCoordinateBasis(basis) || shape.type > 2) return Result::InvalidArgument;
        auto entry = Impl::ExternalEntry{};
        if (!validTags(tags)) return Result::InvalidArgument;
        const auto known = impl_->externals.find(id);
        const auto sameTags = known != impl_->externals.end() && known->second.tags.same(tags);
        if (!sameTags && !entry.tags.set(tags)) return Result::InvalidArgument;
        auto &out = entry.shape;
        out.type = static_cast<world_field::ExternalType>(shape.type);
        if (!toCanonical(basis, SpatialValueKind::Position, shape.center, out.center.data()) ||
            !toCanonical(basis, SpatialValueKind::Vector, shape.velocity, out.velocity.data()))
            return Result::InvalidArgument;
        for (auto axis = 0; axis < 3; ++axis)
        {
            if (!toCanonical(basis, SpatialValueKind::Direction, shape.axes[axis], out.axes[axis].data())) return Result::InvalidArgument;
            const auto length = std::sqrt(out.axes[axis][0] * out.axes[axis][0] + out.axes[axis][1] * out.axes[axis][1] +
                                          out.axes[axis][2] * out.axes[axis][2]);
            if (!(length > 0)) return Result::InvalidArgument;
            for (auto &value : out.axes[axis]) value /= length;
            out.extent[axis] = shape.extent[axis] / basis.unitsPerMetre;
            if (!std::isfinite(out.extent[axis]) || out.extent[axis] < 0) return Result::InvalidArgument;
        }
        // #100: per-shape strength and channels (plain numbers, no units), ignored effect instances.
        if (!std::isfinite(shape.strength)) return Result::InvalidArgument;
        out.strength = shape.strength;
        for (auto k = 0; k < 4; ++k)
        {
            if (!std::isfinite(shape.channels[k])) return Result::InvalidArgument;
            out.channels[k] = shape.channels[k];
        }
        if (shape.ignoredEffectCount > kLbMaxIgnoredEffects || (shape.ignoredEffectCount && !shape.ignoredEffects))
            return Result::InvalidArgument;
        for (std::size_t i = 0; i < shape.ignoredEffectCount; ++i)
        {
            if (!shape.ignoredEffects[i]) return Result::InvalidArgument;
            entry.ignored.push_back(reinterpret_cast<std::uintptr_t>(shape.ignoredEffects[i]));
        }
        // std::map nodes keep their address, so the shape can point at its entry's ignored list.
        auto &stored = impl_->externals[id];
        if (sameTags) entry.tags = std::move(stored.tags);
        stored = std::move(entry);
        stored.shape.ignored = &stored.ignored;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

Result EffectWorld::setFieldOrigin(const double position[3], const CoordinateBasis &basis) noexcept
{
    double origin[3];
    if (!position || !validCoordinateBasis(basis) || !toCanonical(basis, SpatialValueKind::Position, position, origin))
        return Result::InvalidArgument;
    const auto next = std::array<double, 3>{origin[0], origin[1], origin[2]};
    // The lingering wind lives in Field coordinates: a moved origin starts it afresh.
    if (impl_->fieldOriginSet && next != impl_->fieldOrigin) impl_->linger.clear();
    impl_->fieldOrigin = next;
    impl_->fieldOriginSet = true;
    return Result::Ok;
}

Result EffectWorld::fieldOrigin(double position[3], const CoordinateBasis &basis) const noexcept
{
    if (!position || !validCoordinateBasis(basis)) return Result::InvalidArgument;
    toHost(basis, SpatialValueKind::Position, impl_->fieldOrigin.data(), position);
    return Result::Ok;
}

void EffectWorld::clearLingeringWind() noexcept { impl_->linger.clear(); }

void EffectWorld::setScene(std::uint64_t scene) noexcept
{
    if (scene == 0) return;
    if (impl_->scene != 0 && impl_->scene != scene) clearLingeringWind();
    impl_->scene = scene;
}

Result EffectWorld::removeExternalShape(std::uint64_t id) noexcept
{
    impl_->externals.erase(id);
    return Result::Ok;
}

Result EffectWorld::queryFields(const char *const *tags, std::size_t tagCount, std::uint8_t mode, std::uint8_t combine,
                                const double position[3], const CoordinateBasis &basis, FieldQueryResult &out) const noexcept
{
    out = {};
    auto numbers = TagNumbers{};
    if (!numbers.read(tags, tagCount)) return Result::InvalidArgument;
    return queryFields(numbers.names(), mode, combine, position, basis, out);
}

Result EffectWorld::queryFields(SharedNames tags, std::uint8_t mode, std::uint8_t combine, const double position[3],
                                const CoordinateBasis &basis, FieldQueryResult &out) const noexcept
{
    out = {};
    try
    {
        double p[3];
        if (!position || mode > 2 || combine > 2 || !validCoordinateBasis(basis) || !validTags(tags) ||
            !toCanonical(basis, SpatialValueKind::Position, position, p))
            return Result::InvalidArgument;
        for (auto axis = 0; axis < 3; ++axis) p[axis] -= impl_->fieldOrigin[axis];
        const auto query = world_field::TagList::query(tags);
        auto sample = impl_->fieldFrame.query(static_cast<world_field::QueryMode>(mode), query,
                                              static_cast<world_field::Combine>(combine), p);
        for (auto axis = 0; axis < 3; ++axis) sample.nearest[axis] += impl_->fieldOrigin[axis];
        out.influence = sample.influence;
        out.inside = sample.inside;
        out.count = sample.count;
        out.distance = sample.distance * basis.unitsPerMetre;
        toHost(basis, SpatialValueKind::Direction, sample.direction, out.direction);
        toHost(basis, SpatialValueKind::Position, sample.nearest, out.nearest);
        toHost(basis, SpatialValueKind::Vector, sample.force, out.force);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

std::size_t EffectWorld::physicsEvents(FieldPhysicsEvent *out, std::size_t capacity, const CoordinateBasis &basis) const noexcept
{
    const auto &events = impl_->fieldFrame.physicsEvents();
    if (!out || !validCoordinateBasis(basis)) return events.size();
    const auto count = std::min(capacity, events.size());
    const auto mirror = HostToEffect{basis}.mirror;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto &event = events[i];
        auto &host = out[i];
        host = {};
        double position[3];
        for (auto axis = 0; axis < 3; ++axis) position[axis] = event.position[axis] + impl_->fieldOrigin[axis];
        toHost(basis, SpatialValueKind::Position, position, host.position);
        toHost(basis, SpatialValueKind::Direction, event.direction.data(), host.direction);
        host.radius = event.radius * basis.unitsPerMetre;
        host.strength = event.strength * basis.unitsPerMetre;
        host.forceMode = static_cast<std::uint8_t>(event.forceMode);
        host.impulse = event.impulse;
        host.speed = host.strength * (event.impulse ? 1.0 : impl_->fieldSeconds);
        host.host = reinterpret_cast<const SpawnableHost *>(event.instance.host);
        // fieldPush turns around it with a cross product of host vectors, which goes the other way in a mirrored host.
        if (event.forceMode == world_field::ForceMode::Vortex)
            for (auto &value : host.direction) value *= mirror;
    }
    return events.size();
}

void fieldPush(const FieldPhysicsEvent &event, const double body[3], double velocity[3]) noexcept
{
    const double away[3] = {body[0] - event.position[0], body[1] - event.position[1], body[2] - event.position[2]};
    const auto &axis = event.direction;
    double way[3] = {-away[0], -away[1], -away[2]};
    if (event.forceMode == 1) std::copy_n(axis, 3, way);
    if (event.forceMode == 2)
        for (auto i = 0; i < 3; ++i) way[i] = axis[(i + 1) % 3] * away[(i + 2) % 3] - axis[(i + 2) % 3] * away[(i + 1) % 3];
    const auto length = event.forceMode == 1 ? 1.0 : math::deterministic::hypot(way[0], way[1], way[2]);
    const auto weight = event.radius > 0 ? std::max(0.0, 1 - math::deterministic::hypot(away[0], away[1], away[2]) / event.radius) : 0.0;
    for (auto i = 0; i < 3; ++i) velocity[i] = length > 0 ? way[i] / length * event.speed * weight : 0.0;
}
Result EffectWorld::claimOwnerThread() noexcept
{
    if (impl_->active) return Result::Busy;
    impl_->owner = std::this_thread::get_id();
    return Result::Ok;
}
Result EffectWorld::setSharedPoints(std::uint64_t publisher, const char *name, const double *positions, const std::uint64_t *ids,
                                    std::size_t count, const char *const *attributeNames, std::size_t attributeCount,
                                    const float *values, const CoordinateBasis &basis) noexcept
{
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    if (!shared_points::validName(name) || attributeCount > shared_points::kLbMaxSharedAttributes + 1 || // + Alive
        (attributeCount && !attributeNames))
        return Result::InvalidArgument;
    auto& attributes = impl_->publishedAttributes;
    try { attributes.resize(attributeCount); }
    catch (const std::bad_alloc &) { return Result::InsufficientWork; }
    for (auto i = std::size_t{}; i < attributeCount; ++i)
    {
        if (!attributeNames[i]) return Result::InvalidArgument;
        attributes[i] = sharedName(attributeNames[i]);
    }
    return setSharedPoints(publisher, sharedName(name), positions, ids, count, {attributes.data(), attributeCount}, values, basis);
}

Result EffectWorld::setSharedPoints(std::uint64_t publisher, NameId name, const double *positions, const std::uint64_t *ids,
                                    std::size_t count, SharedNames attributeNames, const float *values,
                                    const CoordinateBasis &basis) noexcept
{
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    if (!validCoordinateBasis(basis) || (attributeNames.count && !attributeNames.data) || (count && !positions) ||
        count > shared_points::kLbMaxSharedPublisherPoints)
        return Result::InvalidArgument;
    try
    {
        // Converted once from the host to effect coordinates (#161, #162), kept absolute; setPoints checks that they are
        // finite. The attributes stay as given: the reading effect converts those with a fixed name (#367).
        const auto map = HostToEffect{basis};
        auto canonical = std::vector<double>(count * 3);
        for (auto p = std::size_t{}; p < count; ++p) map.turn(positions + p * 3, map.metresPerUnit, canonical.data() + p * 3);
        return impl_->sharedPoints.setPoints(publisher, name, canonical.data(), ids, count, attributeNames, values, basis);
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
}

Result EffectWorld::removeSharedPointPublisher(std::uint64_t publisher) noexcept
{
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    return impl_->sharedPoints.removePublisher(publisher);
}

Result EffectWorld::setSharedPointSchema(const char *name, const char *const *attributeNames, std::size_t attributeCount,
                                         bool explicitSchema) noexcept
{
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    if (!name || (attributeCount && !attributeNames) || attributeCount > shared_points::kLbMaxSharedAttributes)
        return Result::InvalidArgument;
    try
    {
        auto names = std::vector<std::string>{};
        for (auto i = std::size_t{}; i < attributeCount; ++i)
        {
            if (!attributeNames[i]) return Result::InvalidArgument;
            names.emplace_back(attributeNames[i]);
        }
        return impl_->sharedPoints.setSchema(name, names, explicitSchema);
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
}

Result EffectWorld::danglingSharedReads(std::size_t &count) const noexcept
{
    count = 0;
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    try
    {
        count = impl_->sharedPoints.danglingReads().size();
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
}

Result EffectWorld::danglingSharedRead(std::size_t index, char *name, std::size_t capacity, std::size_t &length) const noexcept
{
    length = 0;
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    if (capacity && !name) return Result::InvalidArgument;
    try
    {
        const auto names = impl_->sharedPoints.danglingReads();
        if (index >= names.size()) return Result::InvalidArgument;
        const auto &text = names[index];
        length = text.size();
        if (capacity)
        {
            const auto copied = std::min(text.size(), capacity - 1);
            std::memcpy(name, text.data(), copied);
            name[copied] = '\0';
        }
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
}

Result EffectWorld::sharedPointStats(const char *name, shared_points::NameStats &out) const noexcept
{
    out = {};
    return name ? impl_->sharedPoints.stats(sharedName(name), out) : Result::InvalidArgument;
}
Result EffectWorld::setViews(const double *positions, std::size_t count, const std::uint64_t *scenes) noexcept
{
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    return effect_world_budget::setViews(impl_->budget, positions, count, scenes);
}

Result EffectWorld::setBudget(const BudgetTable *tiers, std::size_t count) noexcept
{
    if (impl_->owner != std::this_thread::get_id() || impl_->active) return Result::Busy;
    return effect_world_budget::setTiers(impl_->budget, tiers, count);
}

Result EffectWorld::setMaximumEffects(std::size_t count) noexcept
{
    auto &impl = *impl_;
    if (impl.owner != std::this_thread::get_id() || impl.active) return Result::Busy;
    if (!count) count = impl.madeFor;
    if (count > kLbMaxWorldEffects) return Result::InvalidArgument;
    if (count == impl.options.maximumEffects) return Result::Ok;
    try
    {
        // Never smaller than now, so that a failure leaves room for what is allowed.
        impl.makeRoom(std::max(count, impl.options.maximumEffects));
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    impl.options.maximumEffects = count;
    return Result::Ok;
}

Result EffectWorld::setGlobalGameIo(std::shared_ptr<GlobalGameIo> globals) noexcept
{
    auto &impl = *impl_;
    if (impl.owner != std::this_thread::get_id() || impl.active) return Result::Busy;
    if (globals.get() == globalGameIo()) return Result::Ok;
    try
    {
        impl.globals.reset();
        // One that a debugger holds has a reader of its own, of the store that goes.
        for (auto *host : impl.instances)
            if (auto *ports = host->globalPorts(); ports && ports->apart) ports->own.reset();
        if (!globals) return Result::Ok;
        auto next = std::make_unique<GlobalGameIoReader>();
        next->attach(std::move(globals));
        for (auto *host : impl.instances)
        {
            const auto *ports = host->globalPorts();
            const auto apart = ports && ports->apart;
            next->join(*host);
            if (apart) next->lend(*host);
        }
        impl.globals = std::move(next);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

bool EffectWorld::passTime(double delta) noexcept
{
    auto &impl = *impl_;
    if (impl.owner != std::this_thread::get_id() || impl.active) return true; // ask again
    impl.fieldFrame.clear();
    if (impl.linger.size() == 0) return false;
    impl.linger.letGo();
    try
    {
        impl.fieldFrame.settle(&impl.linger, std::isfinite(delta) && delta > 0 ? delta : 0.0);
    }
    catch (...)
    {
        impl.linger.clear();
    }
    return impl.linger.size() != 0;
}

const GlobalGameIo *EffectWorld::globalGameIo() const noexcept
{
    return impl_->globals ? impl_->globals->store.get() : nullptr;
}

GlobalGameIoReader *EffectWorld::globalReader() const noexcept { return impl_->globals.get(); }

void EffectWorld::skipGlobalSignals() noexcept
{
    if (impl_->owner == std::this_thread::get_id() && !impl_->active && impl_->globals) impl_->globals->skip();
}

BudgetUsage EffectWorld::budgetUsage() const noexcept { return impl_->budget.usage; }

Result EffectWorld::budgetGroupUsage(std::size_t index, BudgetGroupUsage &out) const noexcept
{
    return effect_world_budget::groupUsage(impl_->budget, index, out);
}

// #289 (docs/design/instance-tags-and-time.md): game-tag operations.
std::size_t EffectWorld::instanceCount() const noexcept { return impl_->instances.size(); }

void EffectWorld::forgetInstance(SpawnableHost *host) noexcept
{
    auto &instances = impl_->instances;
    const auto found = std::find(instances.begin(), instances.end(), host);
    if (found == instances.end()) return;
    *found = instances.back();
    instances.pop_back();
    if (impl_->globals) impl_->globals->leave(*host);
    host->linkEffectWorld(nullptr);
}

Result EffectWorld::findByGameTags(const GameTagQuery &query, SpawnableHost **hosts, std::size_t capacity,
                                   std::size_t &count) const noexcept
{
    count = 0;
    const auto &impl = *impl_;
    if (impl.owner != std::this_thread::get_id() || impl.active) return Result::Busy;
    if ((capacity && !hosts) || (query.tagCount && !query.tags) || (query.excludeCount && !query.exclude))
        return Result::InvalidArgument;
    for (auto *host : impl.instances)
    {
        if (!host->matchesGameTags(query)) continue;
        if (count < capacity) hosts[count] = host;
        ++count;
    }
    return Result::Ok;
}

Result EffectWorld::applyGameTagOperation(const GameTagQuery &query, GameTagOperation operation, NameId signal,
                                          GameTagOperationResult &out) noexcept
{
    out = {};
    auto &impl = *impl_;
    if (impl.owner != std::this_thread::get_id() || impl.active) return Result::Busy;
    if ((query.tagCount && !query.tags) || (query.excludeCount && !query.exclude)) return Result::InvalidArgument;
    if (operation > GameTagOperation::Stop) return Result::InvalidArgument;
    auto first = Result::Ok;
    for (auto *host : impl.instances)
    {
        if (!host->matchesGameTags(query)) continue;
        ++out.matched;
        auto outcome = StopOutcome::AlreadySignalled;
        const auto result = host->applyGameTagOperation(operation, signal, outcome);
        if (result == Result::Ok && operation == GameTagOperation::Stop && outcome == StopOutcome::Killed) ++out.killed;
        if (result == Result::Ok && operation == GameTagOperation::Stop && outcome == StopOutcome::Signalled) ++out.signalled;
        // One instance's failure never stops the others; the first failure is returned.
        if (result != Result::Ok && first == Result::Ok) first = result;
    }
    return first;
}

} // namespace liberafx
