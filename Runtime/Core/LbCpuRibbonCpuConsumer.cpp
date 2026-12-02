#include "LbCpuRibbonCpuConsumerInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace liberafx::topology {

namespace cpu_ribbon_consumer_detail {
struct Span final {
    const void* data;
    std::size_t count;
    std::size_t elementSize;
};

auto disjoint(const std::array<Span, 5>& spans) noexcept -> bool
{
    auto starts = std::array<std::uintptr_t, 5>{};
    auto ends = std::array<std::uintptr_t, 5>{};
    for (auto index = std::size_t{}; index < spans.size(); ++index)
    {
        const auto& span = spans[index];
        if ((span.count && !span.data) ||
            span.count > (std::numeric_limits<std::size_t>::max)() / span.elementSize)
        {
            return false;
        }
        starts[index] = reinterpret_cast<std::uintptr_t>(span.data);
        const auto bytes = span.count * span.elementSize;
        if (bytes > (std::numeric_limits<std::uintptr_t>::max)() - starts[index])
        {
            return false;
        }
        ends[index] = starts[index] + bytes;
        for (auto prior = std::size_t{}; prior < index; ++prior)
        {
            if (span.count && spans[prior].count && starts[index] < ends[prior] &&
                starts[prior] < ends[index])
            {
                return false;
            }
        }
    }
    return true;
}
}

CpuRibbonCpuConsumer::CpuRibbonCpuConsumer(std::unique_ptr<CpuRibbonPlayback> playback,
    std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
    std::size_t vertexCapacity, std::size_t indexCapacity)
    : thread_(std::this_thread::get_id()), relation_(relation), limits_(limits),
      streamCapacity_(streamCapacity), playback_(std::move(playback)),
      vertices_(vertexCapacity), indices_(indexCapacity)
{
}

auto CpuRibbonCpuConsumer::create(SpawnablePackage package, const SpawnableHostOptions& options,
    std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
    std::size_t vertexCapacity, std::size_t indexCapacity,
    std::shared_ptr<CpuRibbonCpuConsumer>& out) noexcept -> Result
{
    return createWithCoordinateBasis(std::move(package), options, CoordinateBasis{},
        relation, limits, streamCapacity, vertexCapacity, indexCapacity, out);
}

auto CpuRibbonCpuConsumer::createWithCoordinateBasis(SpawnablePackage package,
    const SpawnableHostOptions& options, const CoordinateBasis& basis,
    std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
    std::size_t vertexCapacity, std::size_t indexCapacity,
    std::shared_ptr<CpuRibbonCpuConsumer>& out) noexcept -> Result
{
    if (out || !options.cpuTopologyJournal || !options.cpuTopologyRequireCoordinator ||
        !validCoordinateBasis(basis) || vertexCapacity > 1000000 || indexCapacity > 3000000)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto rootOnly = package.templates.empty() && package.destroyRoutes.empty() &&
            package.signalRoutes.empty() && !package.hasChildDeferredSignals;
        // Experimental child scope frame mode: Spawnable templates (nested,
        // routed, delayed or with root On Destroy) whose scopes are each bound
        // to a playback owner. Every retirement, including route-spawned and
        // same-step scopes, is drained by the Host's synchronous CPU Ribbon
        // barrier inside cpuRibbonAdvance, so ordinary Spawnable lifecycle
        // semantics are kept. Game I/O has no private delivery and stays out.
        const auto childScopes = !package.templates.empty() && package.gameIoPorts.empty();
        auto portNames = std::vector<std::array<char, 128>>{};
        portNames.reserve(package.gameIoPorts.size());
        for (const auto& port : package.gameIoPorts)
        {
            auto name = std::array<char, 128>{};
            if (port.name.size() >= name.size())
            {
                rootOnly = false;
            }
            else
            {
                std::copy(port.name.begin(), port.name.end(), name.begin());
            }
            portNames.push_back(name);
        }
        auto descriptorCount = std::size_t{};
        const auto* descriptors = cpuEmitterNodes(descriptorCount);
        auto raw = std::unique_ptr<SpawnableHost>{};
        auto result = SpawnableHost::create(std::move(package), options, descriptors, descriptorCount, raw);
        if (result != Result::Ok)
        {
            return result;
        }
        result = raw->setCoordinateBasis(basis);
        if (result != Result::Ok)
        {
            return result;
        }
        auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
        auto playback = std::unique_ptr<CpuRibbonPlayback>{};
        result = CpuRibbonPlayback::createForHost(std::move(host), relation, limits, streamCapacity, playback);
        if (result != Result::Ok)
        {
            return result;
        }
        out = std::shared_ptr<CpuRibbonCpuConsumer>(
            new CpuRibbonCpuConsumer(std::move(playback), relation, limits, streamCapacity,
                vertexCapacity, indexCapacity));
        out->rootOnly_ = rootOnly;
        out->childScopes_ = childScopes;
        out->basis_ = basis;
        out->portNames_ = std::move(portNames);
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
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::available() const noexcept -> bool
{
    return thread_ == std::this_thread::get_id() && !active_ && playback_;
}

auto CpuRibbonCpuConsumer::outputPending() const noexcept -> bool
{
    return inputMode_ && (!hostEventsDrained_ || !gameIoEventsDrained_ ||
        hostEventSerial_ || gameIoEventSerial_);
}

auto CpuRibbonCpuConsumer::configureTopology(const CpuTopologyConfig& config) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!rootOnly_ && !childScopes_)
    {
        return Result::UnsupportedBinary;
    }
    if (inputMode_ || frameMode_ || legacyAdvanced_ || trailEnabled_)
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    const auto result = playback_->configureTopology(config);
    if (result == Result::Ok && config.kind != CpuTopologyKind::Chain)
    {
        trailEnabled_ = true;
    }
    return result;
}

auto CpuRibbonCpuConsumer::configureSystemTopology(const std::uint8_t systemId[16],
    const CpuTopologyConfig& config, std::size_t ownerCount) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!rootOnly_ && !childScopes_)
    {
        return Result::UnsupportedBinary;
    }
    if (inputMode_ || frameMode_ || legacyAdvanced_ || (trailEnabled_ && !systemTrails_))
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    const auto result = playback_->configureSystemTopology(systemId, config, ownerCount);
    if (result == Result::Ok && config.kind != CpuTopologyKind::Chain)
    {
        trailEnabled_ = true;
        systemTrails_ = true;
    }
    return result;
}

auto CpuRibbonCpuConsumer::configureTrail(std::size_t maxParticles, std::size_t maxPoints,
    double minDistance) noexcept -> Result
{
    return configureTopology({CpuTopologyKind::Trail, maxParticles, maxPoints, minDistance});
}

auto CpuRibbonCpuConsumer::configureSystemTrail(const std::uint8_t systemId[16], std::size_t maxParticles,
    std::size_t maxPoints, double minDistance, std::size_t ownerCount) noexcept -> Result
{
    return configureSystemTopology(systemId, {CpuTopologyKind::Trail, maxParticles, maxPoints, minDistance}, ownerCount);
}

auto CpuRibbonCpuConsumer::configureSpatial(double radius, std::size_t maxNeighbors,
    std::size_t budget) noexcept -> Result
{
    CpuTopologyConfig cfg{};
    cfg.kind = CpuTopologyKind::Spatial;
    cfg.radius = radius;
    cfg.maxNeighbors = maxNeighbors;
    cfg.budget = budget;
    return configureTopology(cfg);
}

auto CpuRibbonCpuConsumer::configureSystemSpatial(const std::uint8_t systemId[16], double radius,
    std::size_t maxNeighbors, std::size_t budget, std::size_t ownerCount) noexcept -> Result
{
    CpuTopologyConfig cfg{};
    cfg.kind = CpuTopologyKind::Spatial;
    cfg.radius = radius;
    cfg.maxNeighbors = maxNeighbors;
    cfg.budget = budget;
    return configureSystemTopology(systemId, cfg, ownerCount);
}

auto CpuRibbonCpuConsumer::applyTopologyMaterial(const SpawnableScope& scope, const std::uint8_t systemId[16],
    const CpuParticleSnapshot* particles, LibraParticleMaterialValues* values,
    std::size_t count, const std::uint32_t* customSlots, std::size_t slotCount) const noexcept -> Result
{
    return playback_
        ? playback_->applyTopologyMaterial(scope, systemId, particles, values, count, customSlots, slotCount)
        : Result::NotReady;
}

auto CpuRibbonCpuConsumer::advance(double at, double delta) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (inputMode_ || frameMode_)
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    const auto result = playback_->advance(at, delta);
    legacyAdvanced_ = true;
    return result;
}

auto CpuRibbonCpuConsumer::reserveFrame(std::size_t slotIndex, std::uint64_t& ticket) noexcept -> Result
{
    return reserveFrameImpl(slotIndex, ticket, false);
}

auto CpuRibbonCpuConsumer::reserveDetachedCopy(std::size_t slotIndex, std::uint64_t& ticket) noexcept -> Result
{
    return reserveFrameImpl(slotIndex, ticket, true);
}

auto CpuRibbonCpuConsumer::reserveFrameImpl(std::size_t slotIndex, std::uint64_t& ticket,
    bool detachedCopy) noexcept -> Result
{
    try
    {
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!framePathAllowed())
    {
        return Result::UnsupportedBinary;
    }
    if (legacyAdvanced_)
    {
        return Result::NotReady;
    }
    if (outputPending())
    {
        return Result::Busy;
    }
    auto lock = std::lock_guard<std::mutex>{frameMutex_};
    if (!frameAdmission_ || frameFailed_)
    {
        return Result::NotReady;
    }
    if (frameBusy_)
    {
        return Result::Busy;
    }
    if (slotIndex >= frameSlots_.size())
    {
        return Result::InvalidArgument;
    }
    auto& slot = frameSlots_[slotIndex];
    if (slot.state != FrameState::Empty)
    {
        return Result::InsufficientWork;
    }
    if (frameSerial_ == (std::numeric_limits<std::uint64_t>::max)())
    {
        frameAdmission_ = false;
        frameFailed_ = true;
        return Result::CounterOverflow;
    }
    frameMode_ = true;
    inputMode_ = true;
    frameRetention_ = keepAlive;
    slot.ticket = ++frameSerial_;
    slot.state = FrameState::Reserved;
    slot.detachedCopy = detachedCopy;
    ticket = slot.ticket;
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::advanceReserved(std::uint64_t ticket, double at, double delta,
    const CpuRibbonFrameInputs& inputs) noexcept -> Result
{
    try
    {
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        if (!frameAdmission_ || frameFailed_)
        {
            return Result::NotReady;
        }
        if (frameBusy_)
        {
            return Result::Busy;
        }
        const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
            return ticket && slot.ticket == ticket && slot.state == FrameState::Reserved;
        });
        if (found == frameSlots_.end())
        {
            return Result::InvalidHandle;
        }
        if (std::any_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
            return slot.state == FrameState::Advanced || slot.state == FrameState::Issued ||
                slot.state == FrameState::Recording;
        }))
        {
            return Result::Busy;
        }
        if (outputPending())
        {
            return Result::Busy;
        }
        frameBusy_ = true;
    }
    const auto result = advanceWithInputs(at, delta, inputs);
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        frameBusy_ = false;
        const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
            return slot.ticket == ticket && slot.state == FrameState::Reserved;
        });
        if (result != Result::Ok || found == frameSlots_.end())
        {
            // Once inputs may have been published, even Busy/NotReady is not
            // evidence that the whole operation can be safely replayed.
            frameAdmission_ = false;
            frameFailed_ = true;
            return result == Result::Ok ? Result::NotReady : result;
        }
        found->state = FrameState::Advanced;
    }
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::forceScopeReserved(std::uint64_t ticket, const SpawnableScope& scope) noexcept -> Result
{
    try
    {
        auto keepAlive = weak_from_this().lock();
        if (!keepAlive || !available())
        {
            return Result::Busy;
        }
        if (!framePathAllowed() || !frameMode_)
        {
            return Result::UnsupportedBinary;
        }
        const auto hasContainer = std::any_of(std::begin(scope.containerId), std::end(scope.containerId),
            [](std::uint8_t value) { return value != 0; });
        if (scope.kind != SpawnableScopeKind::Instance || scope.instanceId == 0 || !hasContainer)
        {
            // The root is never forced through a boundary frame; use forceTerminate.
            return Result::InvalidArgument;
        }
        const auto admitted = [&]() {
            const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
                return ticket && slot.ticket == ticket && slot.state == FrameState::Reserved;
            });
            if (!frameAdmission_ || frameFailed_ || pendingAction_ != FrameAction::None ||
                completedAction_ != FrameAction::None)
            {
                return Result::NotReady;
            }
            if (frameBusy_ || outputPending())
            {
                return Result::Busy;
            }
            if (found == frameSlots_.end())
            {
                return Result::InvalidHandle;
            }
            if (std::any_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
                return slot.state == FrameState::Advanced || slot.state == FrameState::Issued ||
                    slot.state == FrameState::Recording;
            }))
            {
                return Result::Busy;
            }
            return Result::Ok;
        };
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            const auto admission = admitted();
            if (admission != Result::Ok)
            {
                return admission;
            }
        }
        // A target that no longer exists (already retired, or an unknown
        // container) is rejected before the Host is touched, so a stale
        // request never fails the effect. The slot stays Reserved for the
        // caller to abandon.
        {
            auto guard = Guard{active_};
            auto endTime = double{};
            const auto existing = playback_->scopeEmissionEnd(scope, endTime);
            if (existing != Result::Ok)
            {
                return existing;
            }
        }
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            const auto admission = admitted();
            if (admission != Result::Ok)
            {
                return admission;
            }
            frameBusy_ = true;
        }
        auto result = Result::Ok;
        {
            // Effect time does not advance: the Host retires the target and
            // its descendants (siblings and root remain), then playback
            // reconciles its owners so the prepared frame omits their streams.
            auto guard = Guard{active_};
            result = playback_->forceForPrivateFrame(scope);
        }
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            frameBusy_ = false;
            const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
                return slot.ticket == ticket && slot.state == FrameState::Reserved;
            });
            if (result != Result::Ok || found == frameSlots_.end())
            {
                // The Host may already have retired part of the subtree. Never
                // report a post-touch failure as a stale target (InvalidHandle
                // / InvalidArgument), which callers treat as retryable.
                frameAdmission_ = false;
                frameFailed_ = true;
                const auto staleLooking = result == Result::InvalidHandle || result == Result::InvalidArgument;
                return result == Result::Ok || staleLooking ? Result::NotReady : result;
            }
            found->state = FrameState::Advanced;
        }
        hostEventsDrained_ = false;
        gameIoEventsDrained_ = false;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::prepareFrame(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode, const DrawCommand& draw,
    CpuRibbonCpuSink copy, void* context) noexcept -> Result
{
    return prepareFrameImpl(ticket, systemId, width, options, mode, nullptr, {}, nullptr, draw, copy, context);
}

auto CpuRibbonCpuConsumer::prepareFrame(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode, RibbonProfile profile,
    RibbonProfileSampling sampling, const DrawCommand& draw, CpuRibbonCpuSink copy, void* context) noexcept -> Result
{
    return prepareFrameImpl(ticket, systemId, width, options, mode, &profile, sampling, nullptr, draw, copy, context);
}

auto CpuRibbonCpuConsumer::prepareFrame(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode, RibbonProfile profile,
    RibbonProfileSampling sampling, RibbonWidthWave wave, const DrawCommand& draw,
    CpuRibbonCpuSink copy, void* context) noexcept -> Result
{
    return prepareFrameImpl(ticket, systemId, width, options, mode, &profile, sampling, &wave, draw, copy, context);
}

auto CpuRibbonCpuConsumer::prepareFrameImpl(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode, const RibbonProfile* profile,
    RibbonProfileSampling sampling, const RibbonWidthWave* wave, const DrawCommand& draw,
    CpuRibbonCpuSink copy, void* context) noexcept -> Result
{
    auto frame = CpuRibbonCpuSystemFrame{};
    frame.systemId = systemId;
    frame.width = width;
    frame.options = options;
    frame.mode = mode;
    frame.profile = profile;
    frame.sampling = sampling;
    frame.wave = wave;
    frame.draw = draw;
    frame.copy = copy;
    frame.context = context;
    return prepareFrameSystems(ticket, &frame, 1);
}

void CpuRibbonCpuConsumer::resetSlot(FrameSlot& slot) noexcept
{
    slot.ticket = 0;
    slot.state = FrameState::Empty;
    slot.thread = {};
    slot.detachedCopy = false;
    slot.systemCount = 0;
}

auto CpuRibbonCpuConsumer::prepareFrameSystems(std::uint64_t ticket, const CpuRibbonCpuSystemFrame* systems,
    std::size_t count) noexcept -> Result
{
    try
    {
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
            return ticket && slot.ticket == ticket && slot.state == FrameState::Advanced;
        });
        if (!frameAdmission_ || frameFailed_ || frameBusy_ || found == frameSlots_.end())
        {
            return Result::NotReady;
        }
        auto valid = systems != nullptr && count != 0 && count <= cpuRibbonCpuMaxFrameSystems;
        for (auto index = std::size_t{}; valid && index < count; ++index)
        {
            const auto& frame = systems[index];
            if (!frame.systemId || !frame.copy || (frame.wave && !frame.profile))
            {
                valid = false;
                break;
            }
            for (auto previous = std::size_t{}; previous < index; ++previous)
            {
                if (std::memcmp(systems[previous].systemId, frame.systemId, 16) == 0)
                {
                    valid = false;
                    break;
                }
            }
        }
        if (!valid)
        {
            frameAdmission_ = false;
            frameFailed_ = true;
            return Result::InvalidArgument;
        }
        frameBusy_ = true;
    }
    auto prepareGuard = Guard{preparingFrame_};
    auto streams = std::array<SpawnableCpuTopologyStream, cpuRibbonCpuMaxFrameScopes>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    auto result = copyStreams(streams.data(), streams.size(), written, required);
    if (result == Result::Ok && written > streams.size())
    {
        result = Result::InvalidBinary;
    }
    // Every system is prepared after the single Host advance of this ticket.
    // Any failure fails the whole frame; earlier sinks' copies are discarded
    // by the adapter and none of this ticket is ever published.
    for (auto index = std::size_t{}; result == Result::Ok && index < count; ++index)
    {
        result = prepareSystem(systems[index], streams.data(), written, preparedSystems_[index]);
    }
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        frameBusy_ = false;
        const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
            return slot.ticket == ticket && slot.state == FrameState::Advanced;
        });
        if (result != Result::Ok || found == frameSlots_.end())
        {
            frameAdmission_ = false;
            frameFailed_ = true;
            return result == Result::Ok ? Result::NotReady : result;
        }
        for (auto index = std::size_t{}; index < count; ++index)
        {
            auto& target = found->systems[index];
            const auto& source = preparedSystems_[index];
            target.stamp = source.stamp;
            target.scopeCount = source.scopeCount;
            std::copy_n(source.scopes.begin(), source.scopeCount, target.scopes.begin());
        }
        found->systemCount = count;
        found->state = FrameState::Issued;
    }
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::prepareSystem(const CpuRibbonCpuSystemFrame& frame,
    const SpawnableCpuTopologyStream* streams, std::size_t count, SystemRecord& record) noexcept -> Result
{
    record.stamp = {};
    record.scopeCount = 0;
    if (!preparingFrame_ || (count && !streams))
    {
        return Result::InvalidArgument;
    }
    auto diagnostic = RibbonProfileDiagnostic{};
    auto result = frame.profile ? validateRibbonProfile(*frame.profile, frame.sampling, diagnostic) : Result::Ok;
    if (result == Result::Ok && frame.wave && !frame.profile)
    {
        result = Result::InvalidArgument;
    }
    if (result == Result::Ok && frame.wave)
    {
        result = validateRibbonWidthWave(*frame.wave);
    }
    if (result != Result::Ok)
    {
        return result;
    }
    if (childScopes_)
    {
        // Each owner samples its own scope-local clock (instance age), so the
        // same wave description animates every instance independently.
        result = prepareChildScopes(frame.systemId, frame.width, frame.options, frame.mode, frame.profile,
            frame.sampling, frame.wave, streams, count, frame.draw, frame.copy, frame.context, record.stamp);
        if (result == Result::Ok)
        {
            record.scopeCount = preparedScopeCount_;
            std::copy_n(preparedScopes_.begin(), record.scopeCount, record.scopes.begin());
        }
        return result;
    }
    const auto* end = streams + count;
    const auto* root = std::find_if(streams, end, [&](const auto& stream) {
        return stream.target.scope.kind == SpawnableScopeKind::Effect &&
            std::memcmp(frame.systemId, stream.systemId, 16) == 0;
    });
    if (root == end)
    {
        auto time = EffectTimeSnapshot{};
        auto finished = false;
        result = playback_->timeSnapshot(time, finished);
        if (result != Result::Ok)
        {
            return result;
        }
        if (!finished)
        {
            return Result::NotReady;
        }
        if (copySerial_ == (std::numeric_limits<std::uint64_t>::max)())
        {
            return Result::CounterOverflow;
        }
        // Terminal empty frame has no live stream, epoch or geometry.
        record.stamp = CpuRibbonCpuStamp{{}, 0, 0, ++copySerial_};
        return frame.copy(frame.context, record.stamp, {nullptr, 0}) ? Result::Ok : Result::QueueRejected;
    }
    if (frame.wave)
    {
        result = update(*root, frame.width, frame.options, frame.mode, *frame.profile, frame.sampling, *frame.wave);
    }
    else if (frame.profile)
    {
        result = update(*root, frame.width, frame.options, frame.mode, *frame.profile, frame.sampling);
    }
    else
    {
        result = update(*root, frame.width, frame.options, frame.mode);
    }
    if (result != Result::Ok)
    {
        return result;
    }
    const auto submission = consume(*root, frame.draw, frame.copy, frame.context);
    result = submission.owner != Result::Ok ? submission.owner :
        submission.queue == RenderResult::Ok ? Result::Ok : Result::QueueRejected;
    if (result == Result::Ok)
    {
        record.stamp = {*root, packetEpoch_, packetRevision_, copySerial_};
    }
    return result;
}

auto CpuRibbonCpuConsumer::copyPreparedParticles(std::uint64_t ticket,
    CpuParticleSnapshot* output, std::size_t capacity, std::size_t& written,
    std::size_t& required, CpuRibbonCpuStamp& stamp, EffectTimeSnapshot* time) noexcept -> Result
{
    return copyPreparedSystemParticles(ticket, 0, output, capacity, written, required, stamp, time);
}

auto CpuRibbonCpuConsumer::copyPreparedSystemParticles(std::uint64_t ticket, std::size_t systemIndex,
    CpuParticleSnapshot* output, std::size_t capacity, std::size_t& written,
    std::size_t& required, CpuRibbonCpuStamp& stamp, EffectTimeSnapshot* time) noexcept -> Result
{
    const auto spans = std::array<cpu_ribbon_consumer_detail::Span, 5>{{
        {output, capacity, sizeof(CpuParticleSnapshot)},
        {&written, 1, sizeof(written)},
        {&required, 1, sizeof(required)},
        {&stamp, 1, sizeof(stamp)},
        {time, time ? 1u : 0u, sizeof(EffectTimeSnapshot)}
    }};
    if (!cpu_ribbon_consumer_detail::disjoint(spans))
    {
        return Result::InvalidArgument;
    }
    written = required = 0;
    try
    {
        auto keepAlive = weak_from_this().lock();
        if (!keepAlive || !available())
        {
            return Result::Busy;
        }
        auto selected = CpuRibbonCpuStamp{};
        auto scopeCount = std::size_t{};
        auto scopes = std::array<CpuRibbonCpuScopeLease, cpuRibbonCpuMaxFrameScopes>{};
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            if (!frameAdmission_ || frameFailed_)
            {
                return Result::NotReady;
            }
            if (frameBusy_)
            {
                return Result::Busy;
            }
            const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
                return ticket && slot.ticket == ticket && slot.state == FrameState::Issued;
            });
            if (found == frameSlots_.end())
            {
                return Result::InvalidHandle;
            }
            if (systemIndex >= found->systemCount)
            {
                return Result::InvalidArgument;
            }
            const auto& record = found->systems[systemIndex];
            selected = record.stamp;
            scopeCount = record.scopeCount;
            std::copy_n(record.scopes.begin(), scopeCount, scopes.begin());
            frameBusy_ = true;
        }
        auto guard = Guard{active_};
        auto count = std::size_t{};
        auto result = Result::Ok;
        auto chainTime = double{};
        auto currentTime = EffectTimeSnapshot{};
        if (childScopes_ && selected.epoch)
        {
            // Concatenate every scope that the Ribbon frame appended, in its
            // order. The first pass only counts, so a capacity shortage leaves
            // the output untouched and reports the full requirement.
            struct ScopeCopyContext final {
                std::uint64_t epoch = 0;
                CpuParticleSnapshot* output = nullptr;
                std::size_t count = 0;
            };
            const auto visitScope = [](void* opaque, const SpawnableHost&,
                const CpuTopologyChainFrame& frame) noexcept -> Result {
                auto& state = *static_cast<ScopeCopyContext*>(opaque);
                if (frame.epoch != state.epoch || (frame.particleCount && !frame.particles) ||
                    !std::isfinite(frame.effectTime) || frame.effectTime < 0)
                {
                    return Result::InvalidHandle;
                }
                if (state.output && frame.particleCount)
                {
                    std::copy_n(frame.particles, frame.particleCount, state.output + state.count);
                }
                state.count += frame.particleCount;
                return Result::Ok;
            };
            if (!scopeCount || scopes[0].epoch != selected.epoch)
            {
                result = Result::InvalidHandle;
            }
            auto total = std::size_t{};
            for (auto pass = 0; result == Result::Ok && pass < 2; ++pass)
            {
                auto context = ScopeCopyContext{};
                context.output = pass == 0 ? nullptr : output;
                for (auto index = std::size_t{}; result == Result::Ok && index < scopeCount; ++index)
                {
                    context.epoch = scopes[index].epoch;
                    result = playback_->visitSharedFrame(scopes[index].stream, visitScope, &context);
                    if (result == Result::InsufficientWork)
                    {
                        // Only a Host failure can report this here.
                        result = Result::NotReady;
                    }
                }
                if (result != Result::Ok)
                {
                    break;
                }
                if (pass == 0)
                {
                    total = context.count;
                    if (total > capacity || (total && !output))
                    {
                        count = total;
                        result = Result::InsufficientWork;
                    }
                }
                else if (context.count != total)
                {
                    result = Result::InvalidHandle;
                }
                else
                {
                    count = total;
                }
            }
        }
        else if (selected.epoch)
        {
            struct CopyContext final {
                const CpuRibbonCpuStamp& stamp;
                CpuParticleSnapshot* output;
                std::size_t capacity;
                std::size_t count = 0;
                bool shortage = false;
                double effectTime = 0;
            };
            auto context = CopyContext{selected, output, capacity};
            const auto copy = [](void* opaque, const SpawnableHost&,
                const CpuTopologyChainFrame& frame) noexcept -> Result {
                auto& state = *static_cast<CopyContext*>(opaque);
                if (frame.epoch != state.stamp.epoch || (frame.particleCount && !frame.particles))
                {
                    return Result::InvalidHandle;
                }
                state.count = frame.particleCount;
                state.effectTime = frame.effectTime;
                if (state.count > state.capacity)
                {
                    state.shortage = true;
                    return Result::InsufficientWork;
                }
                if (state.count)
                {
                    std::copy_n(frame.particles, state.count, state.output);
                }
                return Result::Ok;
            };
            result = playback_->visitSharedFrame(selected.stream, copy, &context);
            count = context.count;
            chainTime = context.effectTime;
            // InsufficientWork may also be the Host's terminal failure, not
            // the callback's retryable capacity shortage.
            if (result == Result::InsufficientWork &&
                (!context.shortage || playback_->diagnostic().terminal))
            {
                result = Result::NotReady;
            }
        }
        else if (selected.geometryRevision || !selected.copySerial)
        {
            result = Result::InvalidHandle;
        }
        if (result == Result::Ok && time)
        {
            auto finished = false;
            result = playback_->timeSnapshot(currentTime, finished);
            if (result == Result::InsufficientWork)
            {
                // This is a Host failure, not a particle-buffer shortage.
                result = Result::NotReady;
            }
            if (result == Result::Ok &&
                (!std::isfinite(currentTime.realTime) || !std::isfinite(currentTime.effectTime) ||
                    !std::isfinite(currentTime.realDelta) || !std::isfinite(currentTime.effectDelta) ||
                    !std::isfinite(currentTime.timeScale) ||
                    (!childScopes_ && selected.epoch && currentTime.effectTime != chainTime) ||
                    (!childScopes_ && !selected.epoch && !finished)))
            {
                result = Result::InvalidHandle;
            }
        }
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            frameBusy_ = false;
            if (result != Result::Ok && result != Result::InsufficientWork)
            {
                frameAdmission_ = false;
                frameFailed_ = true;
            }
        }
        if (result == Result::InsufficientWork)
        {
            required = count;
        }
        else if (result == Result::Ok)
        {
            written = required = count;
            stamp = selected;
            if (time)
            {
                *time = currentTime;
            }
        }
        return result;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::beginFrame(std::uint64_t ticket) noexcept -> Result
{
    try
    {
    auto lock = std::lock_guard<std::mutex>{frameMutex_};
    if (!frameAdmission_ || frameFailed_ || frameBusy_)
    {
        return Result::NotReady;
    }
    const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
        return ticket && slot.ticket == ticket && slot.state == FrameState::Issued && !slot.detachedCopy;
    });
    if (found == frameSlots_.end())
    {
        return Result::InvalidHandle;
    }
    found->state = FrameState::Recording;
    found->thread = std::this_thread::get_id();
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::publishDetachedCopy(std::uint64_t ticket) noexcept -> Result
{
    try
    {
        auto keepAlive = weak_from_this().lock();
        if (!keepAlive || !available())
        {
            return Result::Busy;
        }
        auto lock = std::unique_lock<std::mutex>{frameMutex_};
        const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
            return ticket && slot.ticket == ticket && slot.state == FrameState::Issued && slot.detachedCopy;
        });
        if (frameFailed_ || frameBusy_ || found == frameSlots_.end())
        {
            return Result::NotReady;
        }
        resetSlot(*found);
        lock.unlock();
        releaseRetentionIfIdle();
        return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::recordedFrame(std::uint64_t ticket) noexcept -> Result
{
    try
    {
    auto lock = std::lock_guard<std::mutex>{frameMutex_};
    const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
        return ticket && slot.ticket == ticket && slot.state == FrameState::Recording &&
            slot.thread == std::this_thread::get_id();
    });
    if (frameFailed_ || found == frameSlots_.end())
    {
        return Result::NotReady;
    }
    found->state = FrameState::Submitted;
    found->thread = {};
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::abandonFrame(std::uint64_t ticket) noexcept -> Result
{
    try
    {
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    auto lock = std::unique_lock<std::mutex>{frameMutex_};
    const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
        return ticket && slot.ticket == ticket &&
            (slot.state == FrameState::Reserved || slot.state == FrameState::Advanced ||
                slot.state == FrameState::Issued);
    });
    if (frameFailed_ || frameBusy_ || found == frameSlots_.end())
    {
        return Result::NotReady;
    }
    if (frameAdmission_ && found->state != FrameState::Reserved)
    {
        // A committed frame may be cancelled only after closing admission.
        return Result::NotReady;
    }
    resetSlot(*found);
    lock.unlock();
    releaseRetentionIfIdle();
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::completeFrame(std::uint64_t ticket) noexcept -> Result
{
    try
    {
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    auto lock = std::unique_lock<std::mutex>{frameMutex_};
    const auto found = std::find_if(frameSlots_.begin(), frameSlots_.end(), [&](const auto& slot) {
        return ticket && slot.ticket == ticket && slot.state == FrameState::Submitted;
    });
    if (frameFailed_ || frameBusy_ || found == frameSlots_.end())
    {
        return Result::NotReady;
    }
    resetSlot(*found);
    lock.unlock();
    releaseRetentionIfIdle();
    return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::closeFrameAdmission() noexcept -> Result
{
    try
    {
    if (!available())
    {
        return Result::Busy;
    }
    if (legacyAdvanced_ || !framePathAllowed())
    {
        return Result::NotReady;
    }
    auto lock = std::lock_guard<std::mutex>{frameMutex_};
    if (frameBusy_)
    {
        return Result::Busy;
    }
    frameMode_ = true;
    inputMode_ = true;
    frameAdmission_ = false;
    return frameFailed_ ? Result::NotReady : Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::closeForAction(FrameAction action, bool& completed) noexcept -> Result
{
    try
    {
    completed = false;
    if (!frameMode_)
    {
        return Result::Ok;
    }
    auto lock = std::lock_guard<std::mutex>{frameMutex_};
    if (frameBusy_)
    {
        return Result::Busy;
    }
    frameAdmission_ = false;
    if (frameFailed_)
    {
        return Result::NotReady;
    }
    if ((completedAction_ != FrameAction::None && action != FrameAction::None && completedAction_ != action) ||
        (pendingAction_ != FrameAction::None && pendingAction_ != action))
    {
        return Result::Busy;
    }
    if (action != FrameAction::None && completedAction_ == FrameAction::None)
    {
        pendingAction_ = action;
    }
    completed = action != FrameAction::None && completedAction_ == action;
    frameRetention_ = weak_from_this().lock();
    if (!frameRetention_)
    {
        return Result::NotReady;
    }
    return std::any_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
        return slot.state != FrameState::Empty;
    }) ? Result::Busy : Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

void CpuRibbonCpuConsumer::finishFrameAction(FrameAction action, Result result) noexcept
{
    if (!frameMode_)
    {
        return;
    }
    try
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        if (result == Result::Ok)
        {
            pendingAction_ = FrameAction::None;
            completedAction_ = action;
        }
        else
        {
            frameAdmission_ = false;
            frameFailed_ = true;
        }
    }
    catch (...)
    {
        // The retained owner remains pinned on an unknown transition.
    }
}

void CpuRibbonCpuConsumer::releaseRetentionIfIdle() noexcept
{
    try
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        if (!frameBusy_ && !frameFailed_ && pendingAction_ == FrameAction::None && !outputPending() &&
            std::none_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
                return slot.state != FrameState::Empty;
            }))
        {
            frameRetention_.reset();
        }
    }
    catch (...)
    {
        // On unknown state retain rather than releasing an engine cohort.
    }
}

auto CpuRibbonCpuConsumer::timeSnapshot(EffectTimeSnapshot& time, bool& rootFinished) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    const auto publication = eventPublicationStatus();
    if (publication != Result::Ok)
    {
        return publication;
    }
    auto guard = Guard{active_};
    return playback_->timeSnapshot(time, rootFinished);
}

auto CpuRibbonCpuConsumer::rootValue(const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    const auto publication = eventPublicationStatus();
    if (publication != Result::Ok)
    {
        return publication;
    }
    auto guard = Guard{active_};
    return playback_->rootValue(nodeId, out, width);
}

auto CpuRibbonCpuConsumer::childValue(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
    const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    const auto publication = eventPublicationStatus();
    if (publication != Result::Ok)
    {
        return publication;
    }
    auto guard = Guard{active_};
    return playback_->childValue(containerId, instanceId, nodeId, out, width);
}

auto CpuRibbonCpuConsumer::scopeEmissionEnd(const SpawnableScope& scope, double& endTime) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    const auto publication = eventPublicationStatus();
    if (publication != Result::Ok)
    {
        return publication;
    }
    auto guard = Guard{active_};
    return playback_->scopeEmissionEnd(scope, endTime);
}

auto CpuRibbonCpuConsumer::advanceWithInputs(double at, double delta, const CpuRibbonFrameInputs& inputs) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!framePathAllowed())
    {
        return Result::UnsupportedBinary;
    }
    if (legacyAdvanced_ || outputPending())
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    const auto result = playback_->advanceWithInputs(at, delta, inputs);
    if (result == Result::Ok)
    {
        inputMode_ = true;
        hostEventsDrained_ = false;
        gameIoEventsDrained_ = false;
    }
    return result;
}

auto CpuRibbonCpuConsumer::eventPublicationStatus() noexcept -> Result
{
    try
    {
        auto lock = std::lock_guard<std::mutex>{frameMutex_};
        if (frameFailed_)
        {
            return Result::NotReady;
        }
        if (frameBusy_ || std::any_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
            return slot.state == FrameState::Advanced || slot.state == FrameState::Issued ||
                slot.state == FrameState::Recording;
        }))
        {
            return Result::Busy;
        }
        return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::peekHostEvent(SpawnableHostEvent& event, std::uint64_t& serial, bool& available) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !this->available())
    {
        return Result::Busy;
    }
    if (!inputMode_)
    {
        return Result::NotReady;
    }
    const auto publication = eventPublicationStatus();
    if (publication != Result::Ok)
    {
        return publication;
    }
    auto guard = Guard{active_};
    if (!hostEventSerial_ && !hostEventsDrained_)
    {
        if (eventSerial_ == (std::numeric_limits<std::uint64_t>::max)())
        {
            return Result::CounterOverflow;
        }
        auto found = false;
        auto candidate = SpawnableHostEvent{};
        const auto result = playback_->popEvent(candidate, found);
        if (result != Result::Ok)
        {
            return result;
        }
        if (found)
        {
            pendingHostEvent_ = candidate;
            hostEventSerial_ = ++eventSerial_;
        }
        else
        {
            hostEventsDrained_ = true;
        }
    }
    available = hostEventSerial_ != 0;
    if (available)
    {
        event = pendingHostEvent_;
        serial = hostEventSerial_;
    }
    else
    {
        releaseRetentionIfIdle();
    }
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::acknowledgeHostEvent(std::uint64_t serial) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!serial || serial != hostEventSerial_)
    {
        return Result::InvalidHandle;
    }
    hostEventSerial_ = 0;
    pendingHostEvent_ = {};
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::peekGameIoEvent(NamedIoEvent& event, std::uint64_t& serial, bool& available) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !this->available())
    {
        return Result::Busy;
    }
    if (!inputMode_)
    {
        return Result::NotReady;
    }
    const auto publication = eventPublicationStatus();
    if (publication != Result::Ok)
    {
        return publication;
    }
    auto guard = Guard{active_};
    if (!gameIoEventSerial_ && !gameIoEventsDrained_)
    {
        if (eventSerial_ == (std::numeric_limits<std::uint64_t>::max)())
        {
            return Result::CounterOverflow;
        }
        auto found = false;
        auto candidate = NamedIoEvent{};
        const auto result = playback_->popGameIoEvent(candidate, found);
        if (result != Result::Ok)
        {
            return result;
        }
        if (found)
        {
            pendingGameIoEvent_ = candidate;
            gameIoEventSerial_ = ++eventSerial_;
        }
        else
        {
            gameIoEventsDrained_ = true;
        }
    }
    available = gameIoEventSerial_ != 0;
    if (available)
    {
        event = pendingGameIoEvent_;
        serial = gameIoEventSerial_;
    }
    else
    {
        releaseRetentionIfIdle();
    }
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::acknowledgeGameIoEvent(std::uint64_t serial) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!serial || serial != gameIoEventSerial_)
    {
        return Result::InvalidHandle;
    }
    gameIoEventSerial_ = 0;
    pendingGameIoEvent_ = {};
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::gameIoPortName(std::size_t index, std::array<char, 128>& name) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (!rootOnly_ || frameFailed_ || index >= portNames_.size())
    {
        return Result::InvalidArgument;
    }
    name = portNames_[index];
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::copyStreams(SpawnableCpuTopologyStream* output, std::size_t capacity,
    std::size_t& written, std::size_t& required) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        written = required = 0;
        return Result::Busy;
    }
    if (frameMode_ && !preparingFrame_)
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    return playback_->copyStreams(output, capacity, written, required);
}

auto CpuRibbonCpuConsumer::update(const SpawnableCpuTopologyStream& stream, double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (frameMode_ && !preparingFrame_)
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    return playback_->update(stream, width, options, mode);
}

auto CpuRibbonCpuConsumer::update(const SpawnableCpuTopologyStream& stream, double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (frameMode_ && !preparingFrame_)
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    return playback_->update(stream, width, options, mode, profile, sampling);
}

auto CpuRibbonCpuConsumer::update(const SpawnableCpuTopologyStream& stream, double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (frameMode_ && !preparingFrame_)
    {
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    return playback_->update(stream, width, options, mode, profile, sampling, wave);
}

auto CpuRibbonCpuConsumer::copyPacket(void* context, const CpuRibbonPacket& packet) noexcept -> Result
{
    auto& self = *static_cast<CpuRibbonCpuConsumer*>(context);
    if (packet.vertexCount > self.vertices_.size() || packet.indexCount > self.indices_.size())
    {
        return Result::InsufficientWork;
    }
    if ((packet.vertexCount && !packet.vertices) || (packet.indexCount && !packet.indices))
    {
        return Result::InvalidBinary;
    }
    for (auto index = std::size_t{}; index < packet.vertexCount; ++index)
    {
        const auto& input = packet.vertices[index];
        auto vertex = RenderVertex{};
        vertex.position[0] = input.x;
        vertex.position[1] = input.y;
        vertex.position[2] = input.z;
        vertex.uv[0] = input.u;
        vertex.uv[1] = input.v;
        vertex.color[0] = input.r;
        vertex.color[1] = input.g;
        vertex.color[2] = input.b;
        vertex.color[3] = input.a;
        self.vertices_[index] = vertex;
    }
    for (auto index = std::size_t{}; index < packet.indexCount; ++index)
    {
        self.indices_[index] = packet.indices[index];
    }
    self.vertexCount_ = packet.vertexCount;
    self.indexCount_ = packet.indexCount;
    self.packetEpoch_ = packet.epoch;
    self.packetRevision_ = packet.geometryRevision;
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::appendPacket(void* context, const CpuRibbonPacket& packet) noexcept -> Result
{
    auto& self = *static_cast<CpuRibbonCpuConsumer*>(context);
    if ((packet.vertexCount && !packet.vertices) || (packet.indexCount && !packet.indices))
    {
        return Result::InvalidBinary;
    }
    const auto vertexBase = self.vertexCount_;
    const auto indexBase = self.indexCount_;
    if (packet.vertexCount > self.vertices_.size() - vertexBase ||
        packet.indexCount > self.indices_.size() - indexBase ||
        vertexBase + packet.vertexCount > (std::numeric_limits<std::uint32_t>::max)())
    {
        return Result::InsufficientWork;
    }
    for (auto index = std::size_t{}; index < packet.indexCount; ++index)
    {
        // Rebasing is only meaningful for indices inside this scope's packet;
        // a stray index must never reference another instance's vertices.
        if (packet.indices[index] >= packet.vertexCount)
        {
            return Result::InvalidBinary;
        }
    }
    for (auto index = std::size_t{}; index < packet.vertexCount; ++index)
    {
        const auto& input = packet.vertices[index];
        auto vertex = RenderVertex{};
        vertex.position[0] = input.x;
        vertex.position[1] = input.y;
        vertex.position[2] = input.z;
        vertex.uv[0] = input.u;
        vertex.uv[1] = input.v;
        vertex.color[0] = input.r;
        vertex.color[1] = input.g;
        vertex.color[2] = input.b;
        vertex.color[3] = input.a;
        self.vertices_[vertexBase + index] = vertex;
    }
    const auto offset = static_cast<std::uint32_t>(vertexBase);
    for (auto index = std::size_t{}; index < packet.indexCount; ++index)
    {
        self.indices_[indexBase + index] = offset + packet.indices[index];
    }
    self.vertexCount_ = vertexBase + packet.vertexCount;
    self.indexCount_ = indexBase + packet.indexCount;
    self.packetEpoch_ = packet.epoch;
    self.packetRevision_ = packet.geometryRevision;
    return Result::Ok;
}

auto CpuRibbonCpuConsumer::prepareChildScopes(const std::uint8_t systemId[16], double width,
    const LibraFlexiblePlaneOptions& options, RibbonMode mode, const RibbonProfile* profile,
    RibbonProfileSampling sampling, const RibbonWidthWave* wave,
    const SpawnableCpuTopologyStream* streams, std::size_t count,
    const DrawCommand& draw, CpuRibbonCpuSink copy, void* context, CpuRibbonCpuStamp& stamp) noexcept -> Result
{
    if (!childScopes_ || !preparingFrame_ || (count && !streams) || (wave && !profile))
    {
        return Result::InvalidArgument;
    }
    preparedScopeCount_ = 0;
    auto order = std::array<std::size_t, cpuRibbonCpuMaxFrameScopes>{};
    auto selectedCount = std::size_t{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        if (std::memcmp(systemId, streams[index].systemId, 16) != 0)
        {
            continue;
        }
        if (selectedCount >= order.size())
        {
            return Result::InsufficientWork;
        }
        order[selectedCount] = index;
        ++selectedCount;
    }
    // Host listing order is not a contract; draw order must not depend on it.
    std::sort(order.begin(), order.begin() + selectedCount, [&](std::size_t left, std::size_t right) {
        const auto& a = streams[left].target;
        const auto& b = streams[right].target;
        if (a.scope.kind != b.scope.kind)
        {
            return a.scope.kind < b.scope.kind;
        }
        const auto container = std::memcmp(a.scope.containerId, b.scope.containerId, 16);
        if (container != 0)
        {
            return container < 0;
        }
        if (a.scope.instanceId != b.scope.instanceId)
        {
            return a.scope.instanceId < b.scope.instanceId;
        }
        return a.hostGeneration < b.hostGeneration;
    });
    // Update every owner before appending: update() clears the copied
    // geometry, so no scope may be updated after another was appended.
    for (auto position = std::size_t{}; position < selectedCount; ++position)
    {
        const auto& stream = streams[order[position]];
        auto result = Result::Ok;
        if (wave)
        {
            result = update(stream, width, options, mode, *profile, sampling, *wave);
        }
        else if (profile)
        {
            result = update(stream, width, options, mode, *profile, sampling);
        }
        else
        {
            result = update(stream, width, options, mode);
        }
        if (result != Result::Ok)
        {
            return result;
        }
    }
    auto first = CpuRibbonCpuStamp{};
    {
        auto guard = Guard{active_};
        vertexCount_ = indexCount_ = 0;
        for (auto position = std::size_t{}; position < selectedCount; ++position)
        {
            const auto& stream = streams[order[position]];
            packetEpoch_ = packetRevision_ = 0;
            const auto status = playback_->visit(stream, appendPacket, this);
            if (status != Result::Ok)
            {
                vertexCount_ = indexCount_ = 0;
                return status;
            }
            if (!packetEpoch_ || !packetRevision_)
            {
                vertexCount_ = indexCount_ = 0;
                return Result::InvalidBinary;
            }
            if (position == 0)
            {
                first = CpuRibbonCpuStamp{stream, packetEpoch_, packetRevision_, 0};
            }
            preparedScopes_[position] = CpuRibbonCpuScopeLease{stream, packetEpoch_};
        }
    }
    if (copySerial_ == (std::numeric_limits<std::uint64_t>::max)())
    {
        vertexCount_ = indexCount_ = 0;
        return Result::CounterOverflow;
    }
    if (!selectedCount)
    {
        // No live instance of the system: an explicit empty frame, never a
        // retained previous image.
        stamp = CpuRibbonCpuStamp{{}, 0, 0, ++copySerial_};
        return copy(context, stamp, {nullptr, 0}) ? Result::Ok : Result::QueueRejected;
    }
    first.copySerial = ++copySerial_;
    const auto queue = submitCopied(first, draw, copy, context);
    vertexCount_ = indexCount_ = 0;
    if (queue != RenderResult::Ok)
    {
        return Result::QueueRejected;
    }
    stamp = first;
    preparedScopeCount_ = selectedCount;
    return Result::Ok;
}
auto CpuRibbonCpuConsumer::consume(const SpawnableCpuTopologyStream& stream,
    const DrawCommand& draw, CpuRibbonCpuSink callback, void* context) noexcept -> CpuRibbonQueueResult
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return {Result::Busy, RenderResult::NotReady};
    }
    if (frameMode_ && !preparingFrame_)
    {
        return {Result::NotReady, RenderResult::NotReady};
    }
    if (!callback)
    {
        return {Result::InvalidArgument, RenderResult::InvalidArgument};
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    packetEpoch_ = packetRevision_ = 0;
    const auto status = playback_->visit(stream, copyPacket, this);
    if (status != Result::Ok)
    {
        vertexCount_ = indexCount_ = 0;
        return {status, RenderResult::NotReady};
    }
    if (!packetEpoch_ || !packetRevision_)
    {
        return {Result::InvalidBinary, RenderResult::NotReady};
    }
    if (copySerial_ == (std::numeric_limits<std::uint64_t>::max)())
    {
        return {Result::CounterOverflow, RenderResult::NotReady};
    }
    auto stamp = CpuRibbonCpuStamp{stream, packetEpoch_, packetRevision_, ++copySerial_};
    const auto result = submitCopied(stamp, draw, callback, context);
    // Both acceptance and rejection end the borrow; rejection cannot retain
    // anything. A subsequent call must capture and validate a fresh packet.
    vertexCount_ = indexCount_ = 0;
    return {Result::Ok, result};
}

auto CpuRibbonCpuConsumer::submitCopied(const CpuRibbonCpuStamp& stamp, const DrawCommand& draw,
    CpuRibbonCpuSink callback, void* context) noexcept -> RenderResult
{
    struct Delivery final {
        const CpuRibbonCpuStamp& stamp;
        CpuRibbonCpuSink callback;
        void* context;
    };
    auto delivery = Delivery{stamp, callback, context};
    auto command = draw;
    command.primitive = Primitive::Triangles;
    command.geometry = {};
    command.vertices = vertices_.data();
    command.vertexCount = vertexCount_;
    command.indices = indices_.data();
    command.indexCount = indexCount_;
    auto queue = RenderQueue{};
    auto result = queue.initialize(&command, 1);
    if (result == RenderResult::Ok)
    {
        result = queue.begin();
    }
    if (result == RenderResult::Ok && indexCount_)
    {
        result = queue.append(command);
    }
    if (result == RenderResult::Ok)
    {
        result = queue.seal();
    }
    if (result == RenderResult::Ok)
    {
        result = queue.submit([](void* opaque, RenderBatch batch) noexcept -> bool {
            auto& current = *static_cast<Delivery*>(opaque);
            return current.callback(current.context, current.stamp, batch);
        }, &delivery);
    }
    return result;
}

auto CpuRibbonCpuConsumer::forceTerminate(const SpawnableScope& scope) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (frameMode_ &&
        (scope.kind != SpawnableScopeKind::Effect || scope.instanceId != 0 ||
            std::any_of(std::begin(scope.containerId), std::end(scope.containerId),
                [](std::uint8_t value) { return value != 0; })))
    {
        // The owned-frame path only supports the root. Reject before latching
        // an action so a retry cannot silently replace a pending target.
        return Result::UnsupportedBinary;
    }
    auto completed = false;
    const auto admission = closeForAction(FrameAction::Force, completed);
    if (admission != Result::Ok)
    {
        return admission;
    }
    if (outputPending())
    {
        return Result::Busy;
    }
    if (completed)
    {
        releaseRetentionIfIdle();
        return Result::Ok;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    const auto result = frameMode_ ? playback_->forceForPrivateFrame(scope) : playback_->forceTerminate(scope);
    finishFrameAction(FrameAction::Force, result);
    if (result == Result::Ok && inputMode_)
    {
        hostEventsDrained_ = gameIoEventsDrained_ = false;
    }
    return result;
}

auto CpuRibbonCpuConsumer::stop() noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    auto completed = false;
    const auto admission = closeForAction(FrameAction::Stop, completed);
    if (admission != Result::Ok)
    {
        return admission;
    }
    if (outputPending())
    {
        return Result::Busy;
    }
    if (completed)
    {
        releaseRetentionIfIdle();
        return Result::Ok;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    const auto result = frameMode_ ? playback_->stopForPrivateFrame() : playback_->stop();
    finishFrameAction(FrameAction::Stop, result);
    if (result == Result::Ok && inputMode_)
    {
        hostEventsDrained_ = gameIoEventsDrained_ = false;
    }
    return result;
}

auto CpuRibbonCpuConsumer::requestNaturalEnd() noexcept -> Result
{
    try
    {
        auto keepAlive = weak_from_this().lock();
        if (!keepAlive || !available())
        {
            return Result::Busy;
        }
        if (!framePathAllowed() || !frameMode_)
        {
            return Result::UnsupportedBinary;
        }
        if (legacyAdvanced_)
        {
            return Result::NotReady;
        }
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            if (!frameAdmission_ || frameFailed_ || pendingAction_ != FrameAction::None ||
                completedAction_ != FrameAction::None)
            {
                return Result::NotReady;
            }
            if (frameBusy_ || outputPending())
            {
                return Result::Busy;
            }
            if (std::any_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
                return slot.state == FrameState::Advanced || slot.state == FrameState::Issued ||
                    slot.state == FrameState::Recording;
            }))
            {
                return Result::Busy;
            }
            frameBusy_ = true;
        }
        auto result = Result::Ok;
        {
            auto guard = Guard{active_};
            vertexCount_ = indexCount_ = 0;
            result = playback_->requestNaturalEndForPrivateFrame();
        }
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            frameBusy_ = false;
            if (result != Result::Ok)
            {
                // Root On Destroy and routes may already have run.
                frameAdmission_ = false;
                frameFailed_ = true;
                return result;
            }
        }
        hostEventsDrained_ = false;
        gameIoEventsDrained_ = false;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::shutdown() noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    auto completed = false;
    const auto admission = closeForAction(FrameAction::None, completed);
    if (admission != Result::Ok)
    {
        return admission;
    }
    if (outputPending())
    {
        return Result::Busy;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    const auto result = playback_->shutdown();
    if (result == Result::Ok && inputMode_)
    {
        hostEventsDrained_ = gameIoEventsDrained_ = false;
    }
    return result;
}

auto CpuRibbonCpuConsumer::discardDetachedForTeardown(Result& shutdownResult) noexcept -> Result
{
    try
    {
        auto keepAlive = weak_from_this().lock();
        if (!keepAlive || !available())
        {
            return Result::Busy;
        }
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            if (!framePathAllowed() || frameBusy_ || legacyAdvanced_ || (!frameMode_ && inputMode_))
            {
                return Result::NotReady;
            }
            if (std::any_of(frameSlots_.begin(), frameSlots_.end(), [](const auto& slot) {
                return slot.state != FrameState::Empty && !slot.detachedCopy;
            }))
            {
                return Result::Busy;
            }
            frameAdmission_ = false;
            frameBusy_ = true;
        }
        auto guard = Guard{active_};
        const auto status = playback_->shutdown();
        // The exclusive Host is owned solely by this playback. Its destructor
        // serializes owner release even if shutdown could not complete.
        playback_.reset();
        {
            auto lock = std::lock_guard<std::mutex>{frameMutex_};
            for (auto& slot : frameSlots_)
    {
        resetSlot(slot);
    }
            frameBusy_ = false;
            frameFailed_ = true;
            pendingAction_ = FrameAction::None;
            hostEventSerial_ = gameIoEventSerial_ = 0;
            hostEventsDrained_ = gameIoEventsDrained_ = true;
            frameRetention_.reset();
        }
        shutdownResult = status;
        return Result::Ok;
    }
    catch (...)
    {
        // An unknown transition must retain rather than release the owner.
        return Result::NotReady;
    }
}

auto CpuRibbonCpuConsumer::reset(SpawnablePackage package, const SpawnableHostOptions& options) noexcept -> Result
{
    auto keepAlive = weak_from_this().lock();
    if (!keepAlive || !available())
    {
        return Result::Busy;
    }
    if (inputMode_ || frameMode_ || trailEnabled_)
    {
        // A replacement is a distinct owner. Its predecessor and event leases
        // must remain independently alive until the adapter retires them.
        return Result::NotReady;
    }
    auto guard = Guard{active_};
    vertexCount_ = indexCount_ = 0;
    const auto stopped = playback_->shutdown();
    if (stopped != Result::Ok)
    {
        return stopped;
    }
    auto replacement = std::shared_ptr<CpuRibbonCpuConsumer>{};
    const auto result = createWithCoordinateBasis(std::move(package), options, basis_, relation_, limits_,
        streamCapacity_, vertices_.size(), indices_.size(), replacement);
    if (result != Result::Ok)
    {
        return result;
    }
    playback_.swap(replacement->playback_);
    legacyAdvanced_ = false;
    rootOnly_ = replacement->rootOnly_;
    childScopes_ = replacement->childScopes_;
    portNames_.swap(replacement->portNames_);
    return Result::Ok;
}
}
