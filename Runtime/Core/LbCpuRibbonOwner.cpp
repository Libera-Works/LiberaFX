#include "liberafx/LbCpuRibbonOwner.h"
#include "liberafx/internal/LbCpuTrailHistoryInternal.h"
#include "liberafx/internal/LbTopologySequentialScratchInternal.h"
#include "LbCpuRibbonCapacityInternal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

namespace liberafx::topology {

SpawnableCpuRibbonSource::SpawnableCpuRibbonSource(std::shared_ptr<SpawnableHost> host,
    std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    SpawnableDebugTarget target, const std::uint8_t systemId[16]) noexcept
    : host_(std::move(host)), pool_(std::move(pool)), lease_(lease),
      target_(target), valid_(systemId != nullptr)
{
    domain_.scope = target.hostGeneration;
    domain_.generation = 1;
    domain_.instance = target.scope.instanceId;
    std::memcpy(domain_.owner, target.scope.containerId, 16);
    if (systemId)
    {
        std::memcpy(domain_.system, systemId, 16);
    }
}

SpawnableCpuRibbonSource::~SpawnableCpuRibbonSource()
{
    (void)release();
}

Result SpawnableCpuRibbonSource::resolve(SpawnableHost*& host) const noexcept
{
    host = nullptr;
    if (pool_)
    {
        return pool_->lookup(lease_, host);
    }
    host = host_.get();
    return host ? Result::Ok : Result::InvalidHandle;
}

Result SpawnableCpuRibbonSource::claim(SpawnableHost& host, const SpawnableDebugTarget& target,
    const std::uint8_t systemId[16], CpuTopologyCoordinator& coordinator) noexcept
{
    return host.cpuRibbonClaim(target, systemId, coordinator, this);
}

Result SpawnableCpuRibbonSource::release() noexcept
{
    if (!coordinator_.serial)
    {
        return Result::Ok;
    }
    const auto coordinator = coordinator_;
    coordinator_ = {};
    captureToken_ = 0;
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    return host->releaseCpuTopologyCoordinatorForOwner(target_, domain_.system, coordinator);
}

NodeRef SpawnableCpuRibbonSource::domain() const noexcept
{
    return valid_ ? domain_ : NodeRef{};
}

Result SpawnableCpuRibbonSource::validateLifetime() noexcept
{
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    return result == Result::Ok
        ? host->validateCpuTopologyCoordinator(target_, domain_.system, coordinator_) : result;
}

Result SpawnableCpuRibbonSource::inspect(std::size_t& pendingEvents, std::size_t& liveNodes) noexcept
{
    pendingEvents = 0;
    liveNodes = 0;
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    auto inspection = CpuTopologyJournalInspection{};
    const auto status = host->cpuRibbonInspect(target_, domain_.system, coordinator_, inspection, this);
    if (status == Result::Ok)
    {
        pendingEvents = inspection.pendingEvents;
        liveNodes = inspection.liveNodes;
    }
    return status;
}

Result SpawnableCpuRibbonSource::inspectDetailed(CpuTopologyJournalInspection& inspection) noexcept
{
    inspection = {};
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    return result == Result::Ok
        ? host->cpuRibbonInspect(target_, domain_.system, coordinator_, inspection, this) : result;
}

Result SpawnableCpuRibbonSource::capture(CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
    std::size_t& eventCount, Node* nodes, std::size_t nodeCapacity,
    std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept
{
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    const auto status = host->cpuRibbonCapture(target_, domain_.system, coordinator_, events, eventCapacity,
        eventCount, nodes, nodeCapacity, nodeCount, epoch, token, this);
    if (status == Result::Ok)
    {
        captureToken_ = token;
    }
    return status;
}

Result SpawnableCpuRibbonSource::readParticles(CpuParticleSnapshot* particles,
    std::size_t capacity, std::size_t expectedCount) noexcept
{
    if (!valid_ || (capacity && !particles))
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    return host->cpuRibbonReadCapturedParticles(
        target_, domain_.system, coordinator_, captureToken_, particles, capacity, expectedCount, this);
}

Result SpawnableCpuRibbonSource::readEffectTime(double& effectTime) noexcept
{
    effectTime = 0;
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    return host->cpuRibbonCapturedEffectTime(target_, domain_.system, coordinator_, captureToken_, effectTime, this);
}

Result SpawnableCpuRibbonSource::commit(std::uint64_t token) noexcept
{
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    const auto status = host->cpuRibbonCommit(target_, domain_.system, coordinator_, token, this);
    if (status == Result::Ok && captureToken_ == token)
    {
        captureToken_ = 0;
    }
    return status;
}

Result SpawnableCpuRibbonSource::abort(std::uint64_t token) noexcept
{
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    if (result != Result::Ok)
    {
        return result;
    }
    const auto status = host->cpuRibbonAbort(target_, domain_.system, coordinator_, token, this);
    if (status == Result::Ok && captureToken_ == token)
    {
        captureToken_ = 0;
    }
    return status;
}

Result SpawnableCpuRibbonSource::validate(std::uint64_t epoch) noexcept
{
    if (!valid_)
    {
        return Result::InvalidArgument;
    }
    auto host = static_cast<SpawnableHost*>(nullptr);
    const auto result = resolve(host);
    return result == Result::Ok
        ? host->cpuRibbonValidate(target_, domain_.system, coordinator_, epoch, this) : result;
}

namespace cpu_ribbon_owner_detail {

auto sameOptions(const LibraFlexiblePlaneOptions& a, const LibraFlexiblePlaneOptions& b) noexcept -> bool
{
    return a.facing == b.facing && a.uvMode == b.uvMode &&
        a.upX == b.upX && a.upY == b.upY && a.upZ == b.upZ &&
        a.cameraX == b.cameraX && a.cameraY == b.cameraY &&
        a.cameraZ == b.cameraZ && a.repeatLength == b.repeatLength;
}

struct GeometryKey final {
    double widthScale = 0;
    double effectTime = 0;
    LibraFlexiblePlaneOptions plane{};
    RibbonMode mode = RibbonMode::Single;
    bool profileEnabled = false;
    std::uint32_t minimumSegmentsPerEdge = 1;
    double maxNormalizedStep = 1;
    bool waveEnabled = false;
    RibbonWidthWave wave{};
};

auto sameKey(const GeometryKey& a, const GeometryKey& b) noexcept -> bool
{
    return a.widthScale == b.widthScale && a.effectTime == b.effectTime && a.mode == b.mode &&
        a.profileEnabled == b.profileEnabled &&
        (!a.profileEnabled || (a.minimumSegmentsPerEdge == b.minimumSegmentsPerEdge &&
            a.maxNormalizedStep == b.maxNormalizedStep)) &&
        a.waveEnabled == b.waveEnabled &&
        (!a.waveEnabled || (a.wave.amplitude == b.wave.amplitude &&
            a.wave.distanceCycles == b.wave.distanceCycles &&
            a.wave.cyclesPerSecond == b.wave.cyclesPerSecond &&
            a.wave.phaseCycles == b.wave.phaseCycles)) && sameOptions(a.plane, b.plane);
}

auto sameProfileKey(const RibbonProfileKey& a, const RibbonProfileKey& b) noexcept -> bool
{
    return a.distance == b.distance && a.value == b.value &&
        a.inSlope == b.inSlope && a.outSlope == b.outSlope &&
        a.inWeight == b.inWeight && a.outWeight == b.outWeight &&
        a.interpolation == b.interpolation;
}

struct Guard final {
    bool& active;
    explicit Guard(bool& value) noexcept : active(value) { active = true; }
    ~Guard() { active = false; }
};

struct StateStorage final {
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<SequentialTail> tails;
    auto storage() noexcept -> SequentialStorage
    {
        return {nodes.data(), nodes.size(), edges.data(), edges.size(), tails.data(), tails.size()};
    }
};
}

struct CpuRibbonOwner::Impl final {
    struct TrailScratch final {
        std::vector<PathNodeWork> nodes;
        std::vector<std::size_t> edges, queue, pathIndices;
        std::vector<Path> paths;
        std::vector<LibraFlexiblePoint> points;
        std::vector<RibbonStyle> styles;
        TrailScratch(std::size_t particles, std::size_t samples)
            : nodes(particles * samples), edges(particles * (samples - 1)),
              queue(particles * samples), pathIndices(particles * samples),
              paths(particles), points(samples), styles(particles * samples) {}
    };
    CpuRibbonSource& source;
    std::unique_ptr<SpawnableCpuRibbonSource> ownedSource;
    NodeRef domain;
    std::uint32_t relation;
    std::vector<CpuParticleLifecycleEvent> journal;
    std::vector<Node> capturedNodes;
    std::vector<SequentialEvent> events;
    cpu_ribbon_owner_detail::StateStorage states[2];
    SequentialState previous{};
    std::size_t nextState = 0;
    std::vector<CpuParticleSnapshot> particles;
    std::vector<std::size_t> styleScratch;
    std::vector<RibbonStyle> styles;
    std::unique_ptr<internal::CpuTrailHistory> trail;
    std::unique_ptr<TrailScratch> trailScratch;
    bool spatialEnabled = false;
    bool shortestPathEnabled = false;
    bool neighborPropEnabled = false;
    double spatialRadius = 100.0;
    std::size_t spatialMaxNeighbors = 4;
    std::size_t spatialBudget = 1024;
    double shortestPathMaxDistance = 500.0;
    Metric shortestPathMetric = Metric::Hops;
    Falloff shortestPathFalloff = Falloff::Linear;
    Aggregate neighborPropAggregate = Aggregate::Average;
    bool neighborPropIncludeSelf = true;
    std::size_t neighborPropPasses = 1;
    double neighborPropBlendWeight = 0.5;
    std::vector<topology::Node> spatialNodes;
    std::vector<topology::Cell> spatialCells;
    std::vector<topology::Candidate> spatialCandidates;
    std::vector<topology::Edge> spatialEdges;
    std::vector<topology::Distance> shortestPathDistances;
    std::vector<std::uint8_t> shortestPathVisited;
    std::vector<double> propValuesIn, propValuesOut;
    std::vector<std::size_t> propScratch;
    struct TopologyMaterialRecord final {
        std::uint64_t particleId = 0;
        float outputs[static_cast<std::size_t>(CpuTopologyOutputSlot::Count)]{};
    };
    std::vector<TopologyMaterialRecord> topologyMaterialRecords;
    std::size_t topologyMaterialCount = 0;
    std::vector<PathNodeWork> pathNodes;
    std::vector<std::size_t> pathEdges, queue, pathIndices;
    std::vector<Path> paths;
    std::vector<LibraFlexiblePoint> points;
    std::vector<LibraFlexiblePoint> preparedPoints;
    std::vector<RibbonProfileKey> profileKeys, candidateKeys;
    std::size_t profileKeyCount = 0, candidateKeyCount = 0;
    std::size_t firstRequiredPreparedPoints = 0;
    RibbonProfileDiagnostic profileDiagnostic = RibbonProfileDiagnostic::None;
    std::vector<RibbonPath> ranges;
    std::vector<LibraSpriteVertex> vertices;
    std::vector<std::uint32_t> indices;
    RibbonCounts counts{};
    RibbonDiagnostic diagnostic = RibbonDiagnostic::None;
    PathDiagnostic pathDiagnostic = PathDiagnostic::None;
    CpuRibbonCapacityDiagnostic capacity{};
    cpu_ribbon_owner_detail::GeometryKey geometryKey{};
    std::uint64_t epoch = 0;
    std::uint64_t geometryRevision = 0;
    Result blocked = Result::NotReady;
    bool published = false, processed = false, terminal = false, active = false, geometryDirty = false;

    Impl(CpuRibbonSource& value, std::uint32_t relationValue, CpuRibbonLimits limits)
        : source(value), domain(value.domain()), relation(relationValue),
          journal(limits.events), capturedNodes(limits.nodes), events(limits.events),
          particles(limits.nodes), styleScratch(limits.nodes), styles(limits.nodes),
          pathNodes(limits.nodes), pathEdges(limits.edges), queue(limits.nodes),
          pathIndices(limits.pathIndices), paths(limits.paths), points(limits.points),
          preparedPoints(limits.preparedPoints), profileKeys(limits.profileKeys), candidateKeys(limits.profileKeys),
          ranges(limits.paths), vertices(limits.vertices), indices(limits.indices)
    {
        for (auto& state : states)
        {
            state.nodes.resize(limits.nodes);
            state.edges.resize(limits.edges);
            state.tails.resize(limits.groups);
        }
    }

    auto limits() const noexcept -> CpuRibbonLimits
    {
        return {journal.size(), capturedNodes.size(), pathEdges.size(), states[0].tails.size(),
            paths.size(), pathIndices.size(), points.size(), vertices.size(), indices.size(),
            profileKeys.size(), preparedPoints.size()};
    }

    auto rejectInput(Result result) noexcept -> Result
    {
        published = false;
        counts = {};
        blocked = result;
        geometryDirty = processed;
        diagnostic = RibbonDiagnostic::None;
        pathDiagnostic = PathDiagnostic::None;
        profileDiagnostic = RibbonProfileDiagnostic::None;
        capacity = {};
        capacity.available = limits();
        capacity.stage = CpuRibbonCapacityStage::Validate;
        return result;
    }

    auto capacityBounds(std::size_t pending, std::size_t live, std::size_t nodes,
        std::size_t edges, std::size_t tails, RibbonMode mode, bool profileEnabled = false,
        bool topologyOnly = false) noexcept -> bool
    {
        const auto maximum = (std::numeric_limits<std::size_t>::max)();
        const auto planes = mode == RibbonMode::Cross ? std::size_t{2} : std::size_t{1};
        capacity.available = limits();
        capacity.required = {};
        capacity.requiredValid = false;
        capacity.requiredComplete = topologyOnly || !profileEnabled;
        capacity.shortages = 0;
        if (pending > maximum - nodes || pending > maximum - edges)
        {
            cpu_ribbon_owner_detail::markUnrepresentable(capacity);
            return false;
        }
        const auto maxNodes = (std::max)(nodes + pending, live);
        const auto maxEdges = edges + pending;
        if (!topologyOnly && maxEdges > maximum / (6 * planes))
        {
            cpu_ribbon_owner_detail::markUnrepresentable(capacity);
            return false;
        }
        auto& needed = capacity.required;
        needed.events = pending;
        needed.nodes = maxNodes;
        needed.edges = maxEdges;
        needed.groups = (std::max)(tails, pending ? std::size_t{1} : std::size_t{0});
        if (!topologyOnly)
        {
            needed.paths = maxEdges;
            needed.pathIndices = maxEdges * 2;
            needed.points = maxEdges ? maxNodes : 0;
            needed.vertices = maxEdges * 4 * planes;
            needed.indices = maxEdges * 6 * planes;
        }
        capacity.requiredValid = true;
        const auto& available = capacity.available;
        if (available.events < needed.events)
        {
            capacity.shortages |= CpuRibbonShortageEvents;
        }
        if (available.nodes < needed.nodes)
        {
            capacity.shortages |= CpuRibbonShortageNodes;
        }
        if (available.edges < needed.edges)
        {
            capacity.shortages |= CpuRibbonShortageEdges;
        }
        if (available.groups < needed.groups)
        {
            capacity.shortages |= CpuRibbonShortageGroups;
        }
        if (available.paths < needed.paths)
        {
            capacity.shortages |= CpuRibbonShortagePaths;
        }
        if (available.pathIndices < needed.pathIndices)
        {
            capacity.shortages |= CpuRibbonShortagePathIndices;
        }
        if (available.points < needed.points)
        {
            capacity.shortages |= CpuRibbonShortagePoints;
        }
        if (available.vertices < needed.vertices)
        {
            capacity.shortages |= CpuRibbonShortageVertices;
        }
        if (available.indices < needed.indices)
        {
            capacity.shortages |= CpuRibbonShortageIndices;
        }
        capacity.cause = capacity.shortages ? CpuRibbonCapacityCause::OwnerCapacity : CpuRibbonCapacityCause::None;
        return true;
    }

    void geometryCapacity(Result result, View view, const cpu_ribbon_owner_detail::GeometryKey& key) noexcept
    {
        if (result != Result::InsufficientWork)
        {
            return;
        }
        capacity.stage = CpuRibbonCapacityStage::Geometry;
        if (trail)
        {
            capacity.cause = CpuRibbonCapacityCause::Unknown;
            capacity.requiredValid = false;
            capacity.requiredComplete = false;
            capacity.growRetrySafe = false;
            return;
        }
        const auto representable = capacityBounds(0, view.nodeCount, view.nodeCount, view.edgeCount, 0,
            key.mode, key.profileEnabled);
        if (representable && capacity.cause == CpuRibbonCapacityCause::None)
        {
            capacity.cause = CpuRibbonCapacityCause::Unknown;
        }
        if (key.profileEnabled && firstRequiredPreparedPoints)
        {
            cpu_ribbon_owner_detail::recordPreparedPointShortage(capacity, firstRequiredPreparedPoints);
        }
        if (!representable)
        {
            return;
        }
        if (key.profileEnabled)
        {
            profileGeometryBounds(view, key);
        }
    }

    void profileGeometryBounds(View view, const cpu_ribbon_owner_detail::GeometryKey& key) noexcept
    {
        auto pathCount = std::size_t{};
        auto indexCount = std::size_t{};
        auto detail = PathDiagnostic::None;
        const auto status = buildPaths(view, relation, pathNodes.data(), pathNodes.size(),
            pathEdges.data(), pathEdges.size(), queue.data(), queue.size(), paths.data(), paths.size(),
            pathIndices.data(), pathIndices.size(), pathCount, indexCount, detail);
        if (status != Result::Ok)
        {
            return;
        }
        auto maxPrepared = std::size_t{};
        auto totalPoints = std::size_t{};
        auto totalSegments = std::size_t{};
        const auto maximum = (std::numeric_limits<std::size_t>::max)();
        const auto sampling = RibbonProfileSampling{key.minimumSegmentsPerEdge, key.maxNormalizedStep,
            key.effectTime};
        for (auto pathIndex = std::size_t{}; pathIndex < pathCount; ++pathIndex)
        {
            const auto& path = paths[pathIndex];
            if (path.count > points.size())
            {
                return;
            }
            for (auto index = std::size_t{}; index < path.count; ++index)
            {
                const auto nodeIndex = pathIndices[path.offset + index];
                const auto& node = view.nodes[nodeIndex];
                const auto& style = styles[nodeIndex];
                points[index] = {static_cast<float>(node.position[0]), static_cast<float>(node.position[1]),
                    static_cast<float>(node.position[2]), static_cast<float>(style.width),
                    static_cast<float>(style.color[0]), static_cast<float>(style.color[1]),
                    static_cast<float>(style.color[2]), static_cast<float>(style.color[3])};
            }
            auto needed = std::size_t{};
            auto profileDetail = RibbonProfileDiagnostic::None;
            const auto prepared = prepareRibbonProfile(points.data(), path.count,
                {candidateKeys.data(), candidateKeyCount}, sampling, preparedPoints.data(), preparedPoints.size(),
                needed, profileDetail);
            if ((prepared != Result::Ok && prepared != Result::InsufficientWork) || needed < 2)
            {
                return;
            }
            if (needed > maximum - totalPoints || needed - 1 > maximum - totalSegments)
            {
                cpu_ribbon_owner_detail::markUnrepresentable(capacity);
                return;
            }
            maxPrepared = (std::max)(maxPrepared, needed);
            totalPoints += needed;
            totalSegments += needed - 1;
        }
        const auto planes = key.mode == RibbonMode::Cross ? std::size_t{2} : std::size_t{1};
        if (totalPoints > maximum / (2 * planes) || totalSegments > maximum / (6 * planes))
        {
            cpu_ribbon_owner_detail::markUnrepresentable(capacity);
            return;
        }
        capacity.required.paths = pathCount;
        capacity.required.profileKeys = candidateKeyCount;
        capacity.required.preparedPoints = maxPrepared;
        capacity.required.vertices = totalPoints * 2 * planes;
        capacity.required.indices = totalSegments * 6 * planes;
        capacity.shortages &= ~(CpuRibbonShortagePaths | CpuRibbonShortageVertices |
            CpuRibbonShortageIndices | CpuRibbonShortagePreparedPoints);
        if (capacity.available.paths < capacity.required.paths)
        {
            capacity.shortages |= CpuRibbonShortagePaths;
        }
        if (capacity.available.profileKeys < capacity.required.profileKeys)
        {
            capacity.shortages |= CpuRibbonShortageProfileKeys;
        }
        if (capacity.available.preparedPoints < capacity.required.preparedPoints)
        {
            capacity.shortages |= CpuRibbonShortagePreparedPoints;
        }
        if (capacity.available.vertices < capacity.required.vertices)
        {
            capacity.shortages |= CpuRibbonShortageVertices;
        }
        if (capacity.available.indices < capacity.required.indices)
        {
            capacity.shortages |= CpuRibbonShortageIndices;
        }
        capacity.requiredComplete = true;
        capacity.cause = capacity.shortages ? CpuRibbonCapacityCause::OwnerCapacity : CpuRibbonCapacityCause::Unknown;
    }

    auto failCaptured(std::uint64_t token, Result result) noexcept -> Result
    {
        if (trail)
        {
            trail->discard();
        }
        capacity.growRetrySafe = false;
        if (result == Result::InsufficientWork && capacity.cause == CpuRibbonCapacityCause::None)
        {
            capacity.cause = CpuRibbonCapacityCause::Unknown;
        }
        published = false;
        terminal = true;
        counts = {};
        blocked = result;
        if (token)
        {
            const auto abortResult = source.abort(token);
            if (abortResult != Result::Ok && abortResult != Result::InvalidHandle)
            {
                blocked = abortResult;
                return abortResult;
            }
        }
        return result;
    }

    auto commitWithoutPacket(std::uint64_t token, const SequentialState& next,
        std::uint64_t nextEpoch, const cpu_ribbon_owner_detail::GeometryKey& key,
        Result result) noexcept -> Result
    {
        const auto commitResult = source.commit(token);
        if (commitResult != Result::Ok)
        {
            capacity.stage = CpuRibbonCapacityStage::Commit;
            capacity.cause = commitResult == Result::InsufficientWork
                ? CpuRibbonCapacityCause::Unknown : CpuRibbonCapacityCause::None;
            return failCaptured(token, commitResult);
        }
        if (trail && trail->commit() != Result::Ok)
        {
            return failCaptured(0, Result::NotReady);
        }
        previous = next;
        nextState = 1 - nextState;
        epoch = nextEpoch;
        geometryKey = key;
        geometryDirty = false;
        processed = true;
        published = false;
        counts = {};
        blocked = result;
        capacity.growRetrySafe = result == Result::InsufficientWork &&
            capacity.requiredValid && capacity.cause == CpuRibbonCapacityCause::OwnerCapacity;
        return result;
    }

    auto buildGeometry(View view, std::size_t nodeCount,
        const cpu_ribbon_owner_detail::GeometryKey& key, RibbonCounts& nextCounts,
        bool& fatal) noexcept -> Result
    {
        fatal = false;
        nextCounts = {};
        diagnostic = RibbonDiagnostic::None;
        pathDiagnostic = PathDiagnostic::None;
        profileDiagnostic = RibbonProfileDiagnostic::None;
        firstRequiredPreparedPoints = 0;
        if (geometryRevision == (std::numeric_limits<std::uint64_t>::max)())
        {
            fatal = true;
            return Result::CounterOverflow;
        }
        if (trail)
        {
            const auto trailView = trail->view();
            const auto* sourceStyles = trail->styles();
            if (!sourceStyles || !trailScratch || trailView.nodeCount > trailScratch->styles.size())
            {
                fatal = true;
                return Result::NotReady;
            }
            for (auto index = std::size_t{}; index < trailView.nodeCount; ++index)
            {
                auto& style = trailScratch->styles[index];
                style = sourceStyles[index];
                style.width *= key.widthScale;
                if (!std::isfinite(style.width))
                {
                    fatal = true;
                    return Result::ArithmeticOverflow;
                }
            }
            const auto trailWork = RibbonWork{trailScratch->nodes.data(), trailScratch->nodes.size(),
                trailScratch->edges.data(), trailScratch->edges.size(), trailScratch->queue.data(),
                trailScratch->queue.size(), trailScratch->paths.data(), trailScratch->paths.size(),
                trailScratch->pathIndices.data(), trailScratch->pathIndices.size(),
                trailScratch->points.data(), trailScratch->points.size()};
            const auto trailOutput = RibbonOutput{ranges.data(), ranges.size(),
                vertices.data(), vertices.size(), indices.data(), indices.size()};
            auto trailResult = Result::Ok;
            if (key.profileEnabled)
            {
                const auto sampling = RibbonProfileSampling{key.minimumSegmentsPerEdge,
                    key.maxNormalizedStep, key.effectTime};
                const auto profileWork = RibbonProfileWork{{candidateKeys.data(), candidateKeyCount},
                    sampling, preparedPoints.data(), preparedPoints.size()};
                trailResult = key.waveEnabled
                    ? buildRibbon(trailView, relation, trailScratch->styles.data(), trailView.nodeCount,
                        key.plane, trailWork, trailOutput, nextCounts, diagnostic, pathDiagnostic, key.mode,
                        profileWork, key.wave, profileDiagnostic, firstRequiredPreparedPoints)
                    : buildRibbon(trailView, relation, trailScratch->styles.data(), trailView.nodeCount,
                        key.plane, trailWork, trailOutput, nextCounts, diagnostic, pathDiagnostic, key.mode,
                        profileWork, profileDiagnostic, firstRequiredPreparedPoints);
            }
            else
            {
                trailResult = buildRibbon(trailView, relation, trailScratch->styles.data(), trailView.nodeCount,
                    key.plane, trailWork, trailOutput, nextCounts, diagnostic, pathDiagnostic, key.mode);
            }
            fatal = trailResult != Result::Ok;
            return trailResult;
        }
        auto styleCount = std::size_t{};
        auto result = alignCpuRibbonStyles(domain, view.nodes, view.nodeCount,
            particles.data(), nodeCount, key.widthScale, styleScratch.data(),
            styleScratch.size(), styles.data(), styles.size(), styleCount);
        if (result != Result::Ok)
        {
            fatal = result != Result::NonFinite && result != Result::ArithmeticOverflow &&
                result != Result::InvalidArgument;
            return result;
        }
        topologyMaterialCount = 0;
        if (topologyMaterialRecords.size() < view.nodeCount)
        {
            topologyMaterialRecords.resize(view.nodeCount);
        }
        for (auto i = std::size_t{}; i < view.nodeCount; ++i)
        {
            auto& rec = topologyMaterialRecords[i];
            rec = {};
            rec.particleId = view.nodes[i].ref.particle;
            const auto normPos = view.nodeCount > 1
                ? static_cast<float>(i) / static_cast<float>(view.nodeCount - 1)
                : 0.0f;
            rec.outputs[static_cast<std::size_t>(CpuTopologyOutputSlot::PathPosition)] = normPos;
            rec.outputs[static_cast<std::size_t>(CpuTopologyOutputSlot::PathIndex)] = static_cast<float>(i);
            if (trail)
            {
                rec.outputs[static_cast<std::size_t>(CpuTopologyOutputSlot::TrailAge)] =
                    view.nodeCount > 1 ? 1.0f - normPos : 0.0f;
            }
        }
        topologyMaterialCount = view.nodeCount;
        if (spatialEnabled && view.nodeCount >= 2)
        {
            if (view.nodeCount > spatialNodes.size())
            {
                fatal = true;
                return Result::InsufficientWork;
            }
            for (auto index = std::size_t{}; index < view.nodeCount; ++index)
            {
                spatialNodes[index] = view.nodes[index];
            }
            auto writtenEdges = std::size_t{};
            const auto spatialStatus = topology::buildSpatial(
                spatialNodes.data(), view.nodeCount, spatialRadius, spatialMaxNeighbors, spatialBudget,
                spatialCells.data(), spatialCells.size(),
                spatialCandidates.data(), spatialCandidates.size(),
                spatialEdges.data(), spatialEdges.size(), writtenEdges, relation);
            if (spatialStatus != Result::Ok)
            {
                fatal = spatialStatus != Result::InsufficientWork;
                return spatialStatus;
            }
            if (shortestPathEnabled)
            {
                if (view.nodeCount > shortestPathDistances.size() || view.nodeCount > shortestPathVisited.size())
                {
                    fatal = true;
                    return Result::InsufficientWork;
                }
                const auto spatialView = View{spatialNodes.data(), view.nodeCount, spatialEdges.data(), writtenEdges};
                const auto seedIndex = std::size_t{0};
                const auto distStatus = topology::distances(
                    spatialView, &seedIndex, 1, shortestPathMetric, Direction::Outgoing, false, relation,
                    shortestPathMaxDistance, spatialBudget,
                    shortestPathDistances.data(), shortestPathVisited.data(), view.nodeCount);
                if (distStatus != Result::Ok)
                {
                    fatal = distStatus != Result::InsufficientWork;
                    return distStatus;
                }
                auto keptEdges = std::size_t{};
                for (auto eIdx = std::size_t{}; eIdx < writtenEdges; ++eIdx)
                {
                    const auto& edge = spatialEdges[eIdx];
                    if (edge.source < view.nodeCount && edge.target < view.nodeCount &&
                        shortestPathDistances[edge.source].reachable &&
                        shortestPathDistances[edge.target].reachable)
                    {
                        spatialEdges[keptEdges++] = edge;
                    }
                }
                writtenEdges = keptEdges;
                for (auto i = std::size_t{}; i < view.nodeCount && i < styleCount; ++i)
                {
                    auto factor = 0.0;
                    if (!shortestPathDistances[i].reachable)
                    {
                        styles[i].width = 0.0;
                    }
                    else if (shortestPathMaxDistance > 0.0)
                    {
                        factor = 1.0;
                        if (topology::influence(shortestPathDistances[i].value, shortestPathMaxDistance,
                                shortestPathFalloff, factor) == Result::Ok)
                        {
                            styles[i].width *= factor;
                        }
                    }
                    else
                    {
                        factor = 1.0;
                    }
                    if (i < topologyMaterialCount)
                    {
                        auto& out = topologyMaterialRecords[i].outputs;
                        out[static_cast<std::size_t>(CpuTopologyOutputSlot::ShortestPathDistance)] =
                            shortestPathDistances[i].reachable
                                ? static_cast<float>(shortestPathDistances[i].value)
                                : static_cast<float>(shortestPathMaxDistance);
                        out[static_cast<std::size_t>(CpuTopologyOutputSlot::ShortestPathInfluence)] =
                            static_cast<float>(factor);
                        out[static_cast<std::size_t>(CpuTopologyOutputSlot::ShortestPathReachable)] =
                            shortestPathDistances[i].reachable ? 1.0f : 0.0f;
                    }
                }
            }
            if (neighborPropEnabled)
            {
                if (view.nodeCount > propValuesIn.size() || view.nodeCount > propValuesOut.size() ||
                    writtenEdges + 1 > propScratch.size())
                {
                    fatal = true;
                    return Result::InsufficientWork;
                }
                const auto propView = View{spatialNodes.data(), view.nodeCount, spatialEdges.data(), writtenEdges};
                for (auto i = std::size_t{}; i < view.nodeCount; ++i)
                {
                    propValuesIn[i] = i < styleCount ? styles[i].width : 1.0;
                }
                const auto passBudget = std::max<std::size_t>(
                    spatialBudget, view.nodeCount * (writtenEdges + 1));
                for (auto pass = std::size_t{}; pass < neighborPropPasses; ++pass)
                {
                    auto writtenProps = std::size_t{};
                    const auto propStatus = topology::propagateNeighbors(
                        propView, propValuesIn.data(), view.nodeCount,
                        Direction::Either, false, relation, neighborPropAggregate,
                        neighborPropIncludeSelf, EmptyNeighbors::KeepInput, passBudget,
                        propScratch.data(), propScratch.size(),
                        propValuesOut.data(), view.nodeCount, writtenProps);
                    if (propStatus != Result::Ok)
                    {
                        fatal = propStatus != Result::InsufficientWork;
                        return propStatus;
                    }
                    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
                    {
                        propValuesIn[i] = propValuesOut[i];
                    }
                }
                for (auto i = std::size_t{}; i < view.nodeCount && i < styleCount; ++i)
                {
                    const double pairValues[2] = {styles[i].width, propValuesIn[i]};
                    const double pairWeights[2] = {1.0 - neighborPropBlendWeight, neighborPropBlendWeight};
                    auto blended = styles[i].width;
                    if (topology::blend(pairValues, pairWeights, 2, true, blended) == Result::Ok)
                    {
                        styles[i].width = blended;
                    }
                    if (i < topologyMaterialCount)
                    {
                        topologyMaterialRecords[i].outputs[static_cast<std::size_t>(CpuTopologyOutputSlot::PropagationValue)] =
                            static_cast<float>(propValuesIn[i]);
                    }
                }
            }
            for (auto i = std::size_t{}; i < view.nodeCount && i < topologyMaterialCount; ++i)
            {
                auto deg = std::size_t{};
                auto minDist = spatialRadius;
                for (auto eIdx = std::size_t{}; eIdx < writtenEdges; ++eIdx)
                {
                    const auto& edge = spatialEdges[eIdx];
                    if (edge.source == i || edge.target == i)
                    {
                        ++deg;
                        const auto other = edge.source == i ? edge.target : edge.source;
                        if (other < view.nodeCount)
                        {
                            const auto dx = spatialNodes[other].position[0] - spatialNodes[i].position[0];
                            const auto dy = spatialNodes[other].position[1] - spatialNodes[i].position[1];
                            const auto dz = spatialNodes[other].position[2] - spatialNodes[i].position[2];
                            const auto d = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if (d < minDist) minDist = d;
                        }
                    }
                }
                const auto normDeg = spatialMaxNeighbors > 0
                    ? static_cast<float>(deg) / static_cast<float>(spatialMaxNeighbors)
                    : 0.0f;
                auto& out = topologyMaterialRecords[i].outputs;
                out[static_cast<std::size_t>(CpuTopologyOutputSlot::SpatialNeighborCount)] = normDeg;
                out[static_cast<std::size_t>(CpuTopologyOutputSlot::SpatialNearestDistance)] = static_cast<float>(minDist);
                out[static_cast<std::size_t>(CpuTopologyOutputSlot::PropagationNeighborCount)] = normDeg;
            }
            view = View{spatialNodes.data(), view.nodeCount, spatialEdges.data(), writtenEdges};
        }
        const auto work = RibbonWork{pathNodes.data(), pathNodes.size(),
            pathEdges.data(), pathEdges.size(), queue.data(), queue.size(),
            paths.data(), paths.size(), pathIndices.data(), pathIndices.size(),
            points.data(), points.size()};
        const auto output = RibbonOutput{ranges.data(), ranges.size(),
            vertices.data(), vertices.size(), indices.data(), indices.size()};
        if (key.profileEnabled)
        {
            const auto sampling = RibbonProfileSampling{key.minimumSegmentsPerEdge, key.maxNormalizedStep,
                key.effectTime};
            const auto profileWork = RibbonProfileWork{{candidateKeys.data(), candidateKeyCount}, sampling,
                preparedPoints.data(), preparedPoints.size()};
            result = key.waveEnabled
                ? buildRibbon(view, relation, styles.data(), styleCount, key.plane, work, output,
                    nextCounts, diagnostic, pathDiagnostic, key.mode, profileWork, key.wave,
                    profileDiagnostic, firstRequiredPreparedPoints)
                : buildRibbon(view, relation, styles.data(), styleCount, key.plane, work, output,
                    nextCounts, diagnostic, pathDiagnostic, key.mode, profileWork,
                    profileDiagnostic, firstRequiredPreparedPoints);
        }
        else
        {
            result = buildRibbon(view, relation, styles.data(), styleCount,
                key.plane, work, output, nextCounts, diagnostic, pathDiagnostic, key.mode);
        }
        return result;
    }
};

CpuRibbonOwner::CpuRibbonOwner(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
CpuRibbonOwner::~CpuRibbonOwner() = default;

Result CpuRibbonOwner::applyTopologyMaterial(const CpuParticleSnapshot* particles,
    LibraParticleMaterialValues* values, std::size_t count,
    const std::uint32_t* customSlots, std::size_t slotCount) const noexcept
{
    if (!particles || !values || !customSlots || count == 0 || slotCount == 0)
    {
        return count == 0 ? Result::Ok : Result::InvalidArgument;
    }
    const auto& owner = *impl_;
    const auto activeSlots = std::min<std::size_t>(slotCount, 16);
    auto hasTopologySlot = false;
    for (auto lane = std::size_t{}; lane < activeSlots; ++lane)
    {
        if (customSlots[lane] >= cpuTopologyMaterialSlotBase &&
            customSlots[lane] < cpuTopologyMaterialSlotBase + static_cast<std::uint32_t>(CpuTopologyOutputSlot::Count))
        {
            hasTopologySlot = true;
            break;
        }
    }
    if (!hasTopologySlot || owner.topologyMaterialCount == 0)
    {
        return Result::Ok;
    }
    const auto begin = owner.topologyMaterialRecords.data();
    const auto end = begin + owner.topologyMaterialCount;
    for (auto i = std::size_t{}; i < count; ++i)
    {
        const auto pid = particles[i].id;
        auto it = std::lower_bound(begin, end, pid,
            [](const Impl::TopologyMaterialRecord& rec, std::uint64_t id) { return rec.particleId < id; });
        if (it == end || it->particleId != pid)
        {
            continue;
        }
        for (auto lane = std::size_t{}; lane < activeSlots; ++lane)
        {
            const auto slot = customSlots[lane];
            if (slot >= cpuTopologyMaterialSlotBase &&
                slot < cpuTopologyMaterialSlotBase + static_cast<std::uint32_t>(CpuTopologyOutputSlot::Count))
            {
                values[i].custom[lane] = it->outputs[slot - cpuTopologyMaterialSlotBase];
            }
        }
    }
    return Result::Ok;
}

Result CpuRibbonOwner::configureTopology(const CpuTopologyConfig& config) noexcept
{
    switch (config.kind)
    {
    case CpuTopologyKind::Chain:
        return (impl_->processed || impl_->terminal || impl_->trail || impl_->spatialEnabled)
            ? Result::NotReady : Result::Ok;
    case CpuTopologyKind::Trail:
        return configureTrail(config.maxParticles, config.maxPoints, config.minDistance);
    case CpuTopologyKind::Spatial:
        return configureSpatial(config.radius, config.maxNeighbors, config.budget);
    case CpuTopologyKind::ShortestPath:
    {
        if (!std::isfinite(config.maxDistance) || config.maxDistance < 0 || config.maxDistance > 1e15 ||
            (config.metric != Metric::Hops && config.metric != Metric::Weighted) ||
            (config.falloff != Falloff::Linear && config.falloff != Falloff::Smoothstep &&
             config.falloff != Falloff::Constant))
        {
            return Result::InvalidArgument;
        }
        const auto spatialStatus = configureSpatial(config.radius, config.maxNeighbors, config.budget);
        if (spatialStatus != Result::Ok)
        {
            return spatialStatus;
        }
        try
        {
            const auto nodeCap = impl_->capturedNodes.size();
            impl_->shortestPathDistances.resize(nodeCap > 0 ? nodeCap : 1);
            impl_->shortestPathVisited.resize(nodeCap > 0 ? nodeCap : 1);
            impl_->shortestPathMaxDistance = config.maxDistance;
            impl_->shortestPathMetric = config.metric;
            impl_->shortestPathFalloff = config.falloff;
            impl_->shortestPathEnabled = true;
            return Result::Ok;
        }
        catch (const std::bad_alloc&)
        {
            impl_->spatialEnabled = false;
            return Result::InsufficientWork;
        }
    }
    case CpuTopologyKind::NeighborPropagation:
    {
        if (config.passes < 1 || config.passes > 4 ||
            !std::isfinite(config.blendWeight) || config.blendWeight < 0.0 || config.blendWeight > 1.0 ||
            (config.aggregate != Aggregate::Sum && config.aggregate != Aggregate::Average &&
             config.aggregate != Aggregate::Minimum && config.aggregate != Aggregate::Maximum))
        {
            return Result::InvalidArgument;
        }
        const auto spatialStatus = configureSpatial(config.radius, config.maxNeighbors, config.budget);
        if (spatialStatus != Result::Ok)
        {
            return spatialStatus;
        }
        try
        {
            const auto nodeCap = impl_->capturedNodes.size();
            const auto edgeCap = nodeCap * config.maxNeighbors;
            impl_->propValuesIn.resize(nodeCap > 0 ? nodeCap : 1);
            impl_->propValuesOut.resize(nodeCap > 0 ? nodeCap : 1);
            impl_->propScratch.resize(edgeCap + 1);
            impl_->neighborPropAggregate = config.aggregate;
            impl_->neighborPropIncludeSelf = config.includeSelf;
            impl_->neighborPropPasses = config.passes;
            impl_->neighborPropBlendWeight = config.blendWeight;
            impl_->neighborPropEnabled = true;
            return Result::Ok;
        }
        catch (const std::bad_alloc&)
        {
            impl_->spatialEnabled = false;
            return Result::InsufficientWork;
        }
    }
    default:
        return Result::InvalidArgument;
    }
}

Result CpuRibbonOwner::configureTrail(std::size_t maxParticles, std::size_t maxPoints, double minDistance) noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (owner.processed || owner.terminal || owner.trail)
    {
        return Result::NotReady;
    }
    auto trail = std::unique_ptr<internal::CpuTrailHistory>{};
    auto domain = owner.domain;
    if (owner.ownedSource && !owner.ownedSource->valid_)
    {
        domain = {};
        domain.scope = 1;
        domain.generation = 1;
    }
    const auto status = internal::CpuTrailHistory::create(domain, maxParticles, maxPoints,
        minDistance, trail);
    if (status != Result::Ok)
    {
        return status;
    }
    try
    {
        auto scratch = std::make_unique<Impl::TrailScratch>(maxParticles, maxPoints);
        owner.trail = std::move(trail);
        owner.trailScratch = std::move(scratch);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

Result CpuRibbonOwner::configureSpatial(double radius, std::size_t maxNeighbors, std::size_t budget) noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (owner.processed || owner.terminal || owner.trail || owner.spatialEnabled)
    {
        return Result::NotReady;
    }
    if (!std::isfinite(radius) || radius <= 0 || radius > 1e15 ||
        maxNeighbors < 1 || maxNeighbors > 64 || budget < 1 || budget > 65536)
    {
        return Result::InvalidArgument;
    }
    try
    {
        const auto nodeCap = owner.capturedNodes.size();
        const auto edgeCap = nodeCap * maxNeighbors;
        owner.spatialNodes.resize(nodeCap);
        owner.spatialCells.resize(nodeCap > 0 ? nodeCap : 1);
        owner.spatialCandidates.resize(nodeCap > 0 ? nodeCap : 1);
        owner.spatialEdges.resize(edgeCap > 0 ? edgeCap : 1);
        owner.spatialRadius = radius;
        owner.spatialMaxNeighbors = maxNeighbors;
        owner.spatialBudget = budget;
        owner.spatialEnabled = true;
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

Result CpuRibbonOwner::createPreparedForPlayback(std::uint32_t relation, CpuRibbonLimits limits,
    std::unique_ptr<CpuRibbonOwner>& out) noexcept
{
    if (out)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto source = std::unique_ptr<SpawnableCpuRibbonSource>(
            new SpawnableCpuRibbonSource({}, {}, {}, {}, nullptr));
        auto impl = std::make_unique<Impl>(*source, relation, limits);
        impl->ownedSource = std::move(source);
        out.reset(new CpuRibbonOwner(std::move(impl)));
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

Result CpuRibbonOwner::bindForPlayback(std::shared_ptr<SpawnableHost> host,
    std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    SpawnableDebugTarget target, const std::uint8_t systemId[16]) noexcept
{
    auto& owner = *impl_;
    auto* source = owner.ownedSource.get();
    if (owner.active || !source || source->valid_ || source->coordinator_.serial ||
        (!host && !pool) || (host && pool) || !systemId)
    {
        return Result::InvalidArgument;
    }
    auto domain = NodeRef{};
    domain.scope = target.hostGeneration;
    domain.generation = 1;
    domain.instance = target.scope.instanceId;
    std::memcpy(domain.owner, target.scope.containerId, 16);
    std::memcpy(domain.system, systemId, 16);
    if (owner.trail)
    {
        // Rebinding always clears the history, so a pooled owner never
        // carries a retired instance's Trail into a new scope.
        const auto trailStatus = owner.trail->rebind(domain);
        if (trailStatus != Result::Ok)
        {
            return trailStatus;
        }
    }
    auto previous = SequentialState{};
    auto result = resetSequential(domain, owner.relation, previous);
    if (result != Result::Ok)
    {
        return result;
    }
    source->host_ = std::move(host);
    source->pool_ = std::move(pool);
    source->lease_ = lease;
    auto value = static_cast<SpawnableHost*>(nullptr);
    result = source->resolve(value);
    auto coordinator = CpuTopologyCoordinator{};
    if (result == Result::Ok)
    {
        result = source->claim(*value, target, systemId, coordinator);
    }
    if (result != Result::Ok)
    {
        source->host_.reset();
        source->pool_.reset();
        source->lease_ = {};
        return result;
    }
    source->target_ = target;
    source->domain_ = domain;
    source->coordinator_ = coordinator;
    source->captureToken_ = 0;
    source->valid_ = true;
    owner.domain = domain;
    owner.previous = previous;
    owner.nextState = 0;
    owner.profileKeyCount = owner.candidateKeyCount = 0;
    owner.firstRequiredPreparedPoints = 0;
    owner.profileDiagnostic = RibbonProfileDiagnostic::None;
    owner.counts = {};
    owner.diagnostic = RibbonDiagnostic::None;
    owner.pathDiagnostic = PathDiagnostic::None;
    owner.capacity = {};
    owner.geometryKey = {};
    owner.epoch = owner.geometryRevision = 0;
    owner.blocked = Result::NotReady;
    owner.published = owner.processed = owner.terminal = owner.geometryDirty = false;
    return Result::Ok;
}

Result CpuRibbonOwner::releaseForPlayback() noexcept
{
    auto& owner = *impl_;
    auto* source = owner.ownedSource.get();
    if (owner.active || !source)
    {
        return Result::Busy;
    }
    owner.published = false;
    owner.processed = false;
    owner.counts = {};
    owner.blocked = Result::InvalidHandle;
    if (owner.trail)
    {
        owner.trail->reset();
    }
    const auto result = source->release();
    source->valid_ = false;
    source->target_ = {};
    source->domain_ = {};
    source->host_.reset();
    source->pool_.reset();
    source->lease_ = {};
    return result;
}

SpawnableCpuRibbonSource* CpuRibbonOwner::sourceForPlayback() noexcept
{
    return impl_->ownedSource.get();
}

Result CpuRibbonOwner::preflightForPlayback(bool& needsCapture,
    CpuTopologyJournalInspection& inspection) noexcept
{
    needsCapture = false;
    inspection = {};
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (owner.terminal)
    {
        return owner.blocked == Result::CounterOverflow ? owner.blocked : Result::NotReady;
    }
    if (owner.geometryRevision == (std::numeric_limits<std::uint64_t>::max)())
    {
        return Result::CounterOverflow;
    }
    auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
    if (owner.processed)
    {
        const auto status = owner.source.validate(owner.epoch);
        if (status == Result::Ok)
        {
            return Result::Ok;
        }
        if (status != Result::NotReady)
        {
            return status;
        }
    }
    owner.capacity = {};
    owner.capacity.available = owner.limits();
    owner.capacity.stage = CpuRibbonCapacityStage::Inspect;
    const auto status = owner.source.inspectDetailed(inspection);
    if (inspection.valid)
    {
        owner.capacity.countsValid = true;
        owner.capacity.pendingEvents = inspection.pendingEvents;
        owner.capacity.liveNodes = inspection.liveNodes;
        owner.capacity.streamCountsValid = inspection.streamCountsValid;
        owner.capacity.streamsUsed = inspection.streamsUsed;
        owner.capacity.streamCapacity = inspection.streamCapacity;
        if (inspection.streamsUsed < (std::numeric_limits<std::size_t>::max)())
        {
            owner.capacity.streamsRequired = inspection.streamsUsed + 1;
        }
    }
    if (status != Result::Ok)
    {
        if (status == Result::InsufficientWork)
        {
            owner.capacity.cause = inspection.valid && inspection.streamCountsValid && inspection.streamTableFull
                ? CpuRibbonCapacityCause::HostStreamTableFull : CpuRibbonCapacityCause::Unknown;
        }
        return status;
    }
    if (!inspection.valid)
    {
        return Result::InvalidBinary;
    }
    owner.capacity.stage = CpuRibbonCapacityStage::Preflight;
    if (!owner.capacityBounds(inspection.pendingEvents, inspection.liveNodes,
        owner.previous.view.nodeCount, owner.previous.view.edgeCount, owner.previous.tailCount,
        RibbonMode::Single, false, true))
    {
        return Result::ArithmeticOverflow;
    }
    if (owner.capacity.shortages)
    {
        owner.capacity.growRetrySafe = owner.trail == nullptr;
        return Result::InsufficientWork;
    }
    needsCapture = true;
    return Result::Ok;
}

Result CpuRibbonOwner::createUnmanagedForTesting(CpuRibbonSource& source, std::uint32_t relation,
    CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept
{
    return createUnmanagedForTesting(source, relation, limits, 0, out);
}

Result CpuRibbonOwner::createUnmanagedForTesting(CpuRibbonSource& source, std::uint32_t relation,
    CpuRibbonLimits limits, std::uint64_t initialRevision, std::unique_ptr<CpuRibbonOwner>& out) noexcept
{
    out.reset();
    try
    {
        auto impl = std::make_unique<Impl>(source, relation, limits);
        auto result = resetSequential(impl->domain, relation, impl->previous);
        if (result != Result::Ok)
        {
            return result;
        }
        impl->geometryRevision = initialRevision;
        out.reset(new CpuRibbonOwner(std::move(impl)));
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

Result CpuRibbonOwner::createOwned(std::unique_ptr<SpawnableCpuRibbonSource> source,
    std::uint32_t relation, CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept
{
    auto result = createUnmanagedForTesting(*source, relation, limits, out);
    if (result == Result::Ok)
    {
        out->impl_->ownedSource = std::move(source);
    }
    return result;
}

Result CpuRibbonOwner::createForHost(std::shared_ptr<SpawnableHost> host, SpawnableDebugTarget target,
    const std::uint8_t systemId[16], std::uint32_t relation, CpuRibbonLimits limits,
    std::unique_ptr<CpuRibbonOwner>& out) noexcept
{
    out.reset();
    if (!host || !systemId)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto source = std::unique_ptr<SpawnableCpuRibbonSource>(
            new SpawnableCpuRibbonSource(std::move(host), {}, {}, target, systemId));
        auto value = static_cast<SpawnableHost*>(nullptr);
        auto result = source->resolve(value);
        if (result != Result::Ok)
        {
            return result;
        }
        result = value->claimCpuTopologyCoordinator(target, systemId, source->coordinator_);
        if (result != Result::Ok)
        {
            return result;
        }
        return createOwned(std::move(source), relation, limits, out);
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

Result CpuRibbonOwner::createForPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    SpawnableDebugTarget target, const std::uint8_t systemId[16], std::uint32_t relation,
    CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept
{
    out.reset();
    if (!pool || !systemId)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto source = std::unique_ptr<SpawnableCpuRibbonSource>(
            new SpawnableCpuRibbonSource({}, std::move(pool), lease, target, systemId));
        auto value = static_cast<SpawnableHost*>(nullptr);
        auto result = source->resolve(value);
        if (result != Result::Ok)
        {
            return result;
        }
        result = value->claimCpuTopologyCoordinator(target, systemId, source->coordinator_);
        if (result != Result::Ok)
        {
            return result;
        }
        return createOwned(std::move(source), relation, limits, out);
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

Result CpuRibbonOwner::update(double widthScale, const LibraFlexiblePlaneOptions& options) noexcept
{
    return update(widthScale, options, RibbonMode::Single);
}

Result CpuRibbonOwner::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept
{
    return updateImpl(widthScale, options, mode, nullptr, {});
}

Result CpuRibbonOwner::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling) noexcept
{
    return updateImpl(widthScale, options, mode, &profile, sampling);
}

Result CpuRibbonOwner::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave) noexcept
{
    return updateImpl(widthScale, options, mode, &profile, sampling, false, &wave);
}

Result CpuRibbonOwner::maintain() noexcept
{
    return updateImpl(0, {}, RibbonMode::Single, nullptr, {}, true);
}

Result CpuRibbonOwner::retryGeometry() noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (owner.terminal)
    {
        return owner.blocked == Result::CounterOverflow ? owner.blocked : Result::NotReady;
    }
    if (!owner.processed || owner.published ||
        owner.blocked != Result::InsufficientWork || !owner.capacity.growRetrySafe ||
        owner.capacity.stage != CpuRibbonCapacityStage::Geometry)
    {
        return Result::NotReady;
    }
    auto status = Result::NotReady;
    {
        auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
        status = owner.source.validate(owner.epoch);
    }
    if (status != Result::Ok)
    {
        return status;
    }
    const auto key = owner.geometryKey;
    if (!key.profileEnabled)
    {
        return updateImpl(key.widthScale, key.plane, key.mode, nullptr, {});
    }
    const auto profile = RibbonProfile{owner.profileKeys.data(), owner.profileKeyCount};
    const auto sampling = RibbonProfileSampling{key.minimumSegmentsPerEdge, key.maxNormalizedStep, key.effectTime};
    return updateImpl(key.widthScale, key.plane, key.mode, &profile, sampling, false,
        key.waveEnabled ? &key.wave : nullptr);
}

Result CpuRibbonOwner::updateImpl(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    const RibbonProfile* profile, RibbonProfileSampling sampling, bool topologyOnly,
    const RibbonWidthWave* wave) noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (owner.terminal)
    {
        return owner.blocked == Result::CounterOverflow ? owner.blocked : Result::NotReady;
    }
    // Once the last identity has been published, even a nominal no-op update
    // fails closed. This check precedes all capacity preflights so a caller
    // cannot enter a futile grow/retry loop with an exhausted revision.
    if (owner.geometryRevision == (std::numeric_limits<std::uint64_t>::max)())
    {
        owner.published = false;
        owner.counts = {};
        owner.terminal = true;
        owner.blocked = Result::CounterOverflow;
        owner.capacity = {};
        owner.capacity.available = owner.limits();
        owner.capacity.stage = CpuRibbonCapacityStage::Geometry;
        if (owner.ownedSource)
        {
            (void)owner.ownedSource->release();
        }
        return owner.blocked;
    }
    if (!topologyOnly && !std::isfinite(widthScale))
    {
        return owner.rejectInput(Result::NonFinite);
    }
    if (!topologyOnly && widthScale < 0)
    {
        return owner.rejectInput(Result::InvalidArgument);
    }
    if (!topologyOnly && mode != RibbonMode::Single && mode != RibbonMode::Cross)
    {
        return owner.rejectInput(Result::InvalidArgument);
    }
    if (wave && !profile)
    {
        return owner.rejectInput(Result::InvalidArgument);
    }
    // The Host's captured clock is scope-local: root age for the root scope
    // and instance age for a Spawnable instance, so a child wave never runs
    // on the root clock.
    if (wave)
    {
        const auto waveStatus = validateRibbonWidthWave(*wave);
        if (waveStatus != Result::Ok)
        {
            return owner.rejectInput(waveStatus);
        }
    }
    auto planeCounts = LibraFlexiblePlaneCounts{};
    if (!topologyOnly && libra_flexible_plane_generate(nullptr, 0, &options, nullptr, 0,
        nullptr, 0, &planeCounts) != LIBRA_OK)
    {
        return owner.rejectInput(Result::InvalidArgument);
    }
    auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
    if (profile)
    {
        auto detail = RibbonProfileDiagnostic::None;
        auto validationProfile = *profile;
        if (profile->keys && profile->keyCount && profile->keyCount <= 10000 &&
            profile->keyCount <= owner.candidateKeys.size())
        {
            std::copy_n(profile->keys, profile->keyCount, owner.candidateKeys.data());
            validationProfile.keys = owner.candidateKeys.data();
        }
        const auto validation = validateRibbonProfile(validationProfile, sampling, detail);
        if (validation != Result::Ok)
        {
            owner.rejectInput(validation);
            owner.profileDiagnostic = detail;
            owner.diagnostic = RibbonDiagnostic::Profile;
            return validation;
        }
        if (profile->keyCount > owner.candidateKeys.size())
        {
            const auto status = owner.source.validateLifetime();
            if (status != Result::Ok)
            {
                owner.published = false;
                owner.counts = {};
                owner.blocked = status;
                owner.geometryDirty = owner.processed;
                owner.capacity = {};
                owner.capacity.available = owner.limits();
                owner.capacity.stage = CpuRibbonCapacityStage::Validate;
                if (status == Result::InsufficientWork)
                {
                    owner.capacity.cause = CpuRibbonCapacityCause::Unknown;
                }
                return status;
            }
            owner.published = false;
            owner.counts = {};
            owner.blocked = Result::InsufficientWork;
            owner.geometryDirty = owner.processed;
            owner.capacity = {};
            owner.capacity.available = owner.limits();
            owner.capacity.required.profileKeys = profile->keyCount;
            owner.capacity.requiredValid = true;
            owner.capacity.requiredComplete = false;
            owner.capacity.shortages = CpuRibbonShortageProfileKeys;
            owner.capacity.stage = CpuRibbonCapacityStage::Preflight;
            owner.capacity.cause = CpuRibbonCapacityCause::OwnerCapacity;
            owner.capacity.growRetrySafe = owner.trail == nullptr;
            return owner.blocked;
        }
        owner.candidateKeyCount = profile->keyCount;
    }
    else
    {
        owner.candidateKeyCount = 0;
    }
    if (owner.processed)
    {
        const auto status = owner.source.validate(owner.epoch);
        if (status == Result::Ok)
        {
            if (topologyOnly)
            {
                return Result::Ok;
            }
            auto key = cpu_ribbon_owner_detail::GeometryKey{
                widthScale, owner.geometryKey.effectTime, options, mode, profile != nullptr,
                sampling.minimumSegmentsPerEdge, sampling.maxNormalizedStep};
            key.waveEnabled = wave != nullptr;
            if (wave)
            {
                key.wave = *wave;
            }
            const auto sameKeys = !profile || (owner.profileKeyCount == owner.candidateKeyCount &&
                std::equal(owner.profileKeys.begin(), owner.profileKeys.begin() + owner.profileKeyCount,
                    owner.candidateKeys.begin(), cpu_ribbon_owner_detail::sameProfileKey));
            if (!owner.geometryDirty && sameKeys && cpu_ribbon_owner_detail::sameKey(owner.geometryKey, key))
            {
                return owner.published ? Result::Ok : owner.blocked;
            }
            // Retained topology and particle styles come from the already
            // committed capture. No second journal drain is allowed here.
            owner.published = false;
            owner.counts = {};
            owner.capacity = {};
            owner.capacity.available = owner.limits();
            auto counts = RibbonCounts{};
            auto fatal = false;
            const auto result = owner.buildGeometry(owner.previous.view, owner.previous.view.nodeCount,
                key, counts, fatal);
            if (!fatal)
            {
                owner.geometryCapacity(result, owner.previous.view, key);
            }
            else if (result == Result::InsufficientWork)
            {
                owner.capacity.stage = CpuRibbonCapacityStage::Geometry;
                owner.capacity.cause = CpuRibbonCapacityCause::Unknown;
            }
            owner.capacity.growRetrySafe = !fatal && result == Result::InsufficientWork &&
                owner.capacity.requiredValid &&
                owner.capacity.cause == CpuRibbonCapacityCause::OwnerCapacity;
            owner.geometryKey = key;
            owner.profileKeys.swap(owner.candidateKeys);
            owner.profileKeyCount = owner.candidateKeyCount;
            owner.geometryDirty = false;
            owner.blocked = result;
            if (fatal)
            {
                owner.terminal = true;
                if (owner.ownedSource)
                {
                    (void)owner.ownedSource->release();
                }
                return result;
            }
            if (result == Result::Ok)
            {
                owner.counts = counts;
                ++owner.geometryRevision;
                owner.published = true;
                owner.capacity = {};
                owner.capacity.available = owner.limits();
            }
            return result;
        }
        if (status == Result::Busy)
        {
            return owner.rejectInput(status);
        }
        owner.published = false;
        owner.counts = {};
        owner.blocked = status;
        owner.geometryDirty = owner.processed;
        if (status != Result::NotReady)
        {
            owner.capacity = {};
            owner.capacity.available = owner.limits();
            owner.capacity.stage = CpuRibbonCapacityStage::Validate;
            if (status == Result::InsufficientWork)
            {
                owner.capacity.cause = CpuRibbonCapacityCause::Unknown;
            }
            return status;
        }
        owner.processed = false;
    }
    auto eventCount = std::size_t{};
    auto nodeCount = std::size_t{};
    auto epoch = std::uint64_t{};
    auto token = std::uint64_t{};
    owner.diagnostic = RibbonDiagnostic::None;
    owner.pathDiagnostic = PathDiagnostic::None;
    owner.capacity = {};
    owner.capacity.available = owner.limits();
    owner.capacity.stage = CpuRibbonCapacityStage::Inspect;
    auto inspection = CpuTopologyJournalInspection{};
    auto result = owner.source.inspectDetailed(inspection);
    if (inspection.valid)
    {
        owner.capacity.countsValid = true;
        owner.capacity.pendingEvents = inspection.pendingEvents;
        owner.capacity.liveNodes = inspection.liveNodes;
        owner.capacity.streamCountsValid = inspection.streamCountsValid;
        owner.capacity.streamsUsed = inspection.streamsUsed;
        owner.capacity.streamCapacity = inspection.streamCapacity;
        if (inspection.streamCountsValid &&
            inspection.streamsUsed < (std::numeric_limits<std::size_t>::max)())
        {
            owner.capacity.streamsRequired = inspection.streamsUsed + 1;
        }
    }
    if (result != Result::Ok)
    {
        if (result == Result::InsufficientWork)
        {
            if (inspection.valid)
            {
                (void)owner.capacityBounds(inspection.pendingEvents, inspection.liveNodes,
                    owner.previous.view.nodeCount, owner.previous.view.edgeCount, owner.previous.tailCount, mode,
                    profile != nullptr, topologyOnly || owner.trail != nullptr);
            }
            owner.capacity.cause = inspection.valid && inspection.streamCountsValid && inspection.streamTableFull
                ? CpuRibbonCapacityCause::HostStreamTableFull : CpuRibbonCapacityCause::Unknown;
        }
        owner.blocked = result;
        return result;
    }
    if (!inspection.valid)
    {
        owner.capacity.cause = CpuRibbonCapacityCause::Unknown;
        owner.blocked = Result::InvalidBinary;
        return owner.blocked;
    }
    const auto pendingEvents = inspection.pendingEvents;
    const auto liveNodes = inspection.liveNodes;
    // Every CPU lifecycle event could be a birth. This conservative bound
    // covers peak intermediate nodes and edges, including transient births.
    // CPU conversion always uses group zero, requiring at most one tail.
    owner.capacity.stage = CpuRibbonCapacityStage::Preflight;
    if (!owner.capacityBounds(pendingEvents, liveNodes, owner.previous.view.nodeCount,
        owner.previous.view.edgeCount, owner.previous.tailCount, mode, profile != nullptr,
        topologyOnly || owner.trail != nullptr))
    {
        owner.blocked = Result::ArithmeticOverflow;
        return owner.blocked;
    }
    if (owner.capacity.shortages)
    {
        owner.capacity.growRetrySafe = owner.trail == nullptr;
        owner.blocked = Result::InsufficientWork;
        return owner.blocked;
    }
    owner.capacity.stage = CpuRibbonCapacityStage::Capture;
    result = owner.source.capture(owner.journal.data(), owner.journal.size(), eventCount,
        owner.capturedNodes.data(), owner.capturedNodes.size(), nodeCount, epoch, token);
    if (result != Result::Ok)
    {
        if (result == Result::InsufficientWork)
        {
            owner.capacity.cause = CpuRibbonCapacityCause::Unknown;
        }
        owner.blocked = result;
        return result;
    }
    if (!token || !epoch || eventCount > owner.journal.size() || nodeCount > owner.capturedNodes.size() ||
        eventCount != pendingEvents || nodeCount != liveNodes)
    {
        return owner.failCaptured(token, Result::InvalidBinary);
    }
    auto converted = std::size_t{};
    result = convertCpuTopologyEvents(owner.domain, owner.journal.data(), eventCount,
        owner.events.data(), owner.events.size(), converted);
    if (result != Result::Ok)
    {
        return owner.failCaptured(token, result);
    }
    auto next = SequentialState{};
    owner.capacity.stage = CpuRibbonCapacityStage::Sequential;
    result = internal::updateSequentialWithScratch(owner.previous, owner.events.data(), converted,
        owner.capturedNodes.data(), nodeCount, owner.states[owner.nextState].storage(),
        owner.styleScratch.data(), owner.styleScratch.size(), next);
    if (result != Result::Ok)
    {
        return owner.failCaptured(token, result);
    }
    owner.capacity.stage = CpuRibbonCapacityStage::ParticleRead;
    result = owner.source.readParticles(owner.particles.data(), owner.particles.size(), nodeCount);
    if (result != Result::Ok)
    {
        return owner.failCaptured(token, result);
    }
    auto effectTime = double{};
    result = owner.source.readEffectTime(effectTime);
    if (result != Result::Ok)
    {
        return owner.failCaptured(token, result);
    }
    if (!std::isfinite(effectTime) || effectTime < 0)
    {
        return owner.failCaptured(token, Result::InvalidArgument);
    }
    if (owner.trail)
    {
        auto aligned = std::size_t{};
        result = alignCpuRibbonStyles(owner.domain, next.view.nodes, next.view.nodeCount,
            owner.particles.data(), nodeCount, 1, owner.styleScratch.data(), owner.styleScratch.size(),
            owner.styles.data(), owner.styles.size(), aligned);
        if (result == Result::Ok)
        {
            result = owner.trail->stage(next.view.nodes, owner.styles.data(), aligned,
                effectTime, owner.relation);
        }
        if (result != Result::Ok)
        {
            return owner.failCaptured(token, result);
        }
    }
    if (topologyOnly)
    {
        auto key = owner.geometryKey;
        key.effectTime = effectTime;
        const auto status = owner.commitWithoutPacket(token, next, epoch, key, Result::NotReady);
        if (status != Result::NotReady || owner.terminal)
        {
            return status;
        }
        owner.geometryDirty = true;
        owner.capacity = {};
        owner.capacity.available = owner.limits();
        return Result::Ok;
    }
    auto key = cpu_ribbon_owner_detail::GeometryKey{widthScale, effectTime, options, mode, profile != nullptr,
        sampling.minimumSegmentsPerEdge, sampling.maxNormalizedStep};
    key.waveEnabled = wave != nullptr;
    if (wave)
    {
        key.wave = *wave;
    }
    auto counts = RibbonCounts{};
    auto fatal = false;
    owner.capacity.stage = CpuRibbonCapacityStage::Geometry;
    result = owner.buildGeometry(next.view, nodeCount, key, counts, fatal);
    if (!fatal)
    {
        owner.geometryCapacity(result, next.view, key);
    }
    owner.profileKeys.swap(owner.candidateKeys);
    owner.profileKeyCount = owner.candidateKeyCount;
    if (result != Result::Ok)
    {
        return fatal ? owner.failCaptured(token, result)
            : owner.commitWithoutPacket(token, next, epoch, key, result);
    }
    owner.capacity.stage = CpuRibbonCapacityStage::Commit;
    result = owner.source.commit(token);
    if (result != Result::Ok)
    {
        return owner.failCaptured(token, result);
    }
    if (owner.trail && owner.trail->commit() != Result::Ok)
    {
        return owner.failCaptured(0, Result::NotReady);
    }
    owner.previous = next;
    owner.nextState = 1 - owner.nextState;
    owner.counts = counts;
    owner.geometryKey = key;
    owner.geometryDirty = false;
    ++owner.geometryRevision;
    owner.epoch = epoch;
    owner.blocked = Result::NotReady;
    owner.processed = true;
    owner.published = true;
    owner.capacity = {};
    owner.capacity.available = owner.limits();
    return Result::Ok;
}

Result CpuRibbonOwner::grow(CpuRibbonLimits limits) noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (owner.terminal)
    {
        return owner.blocked == Result::CounterOverflow ? owner.blocked : Result::NotReady;
    }
    if (owner.trail)
    {
        return Result::UnsupportedBinary;
    }
    if (limits.events < owner.journal.size() || limits.nodes < owner.capturedNodes.size() ||
        limits.edges < owner.pathEdges.size() || limits.groups < owner.states[0].tails.size() ||
        limits.paths < owner.paths.size() || limits.pathIndices < owner.pathIndices.size() ||
        limits.points < owner.points.size() || limits.vertices < owner.vertices.size() ||
        limits.indices < owner.indices.size() || limits.profileKeys < owner.profileKeys.size() ||
        limits.preparedPoints < owner.preparedPoints.size())
    {
        return Result::InvalidArgument;
    }
    auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
    const auto status = owner.source.validateLifetime();
    if (status != Result::Ok)
    {
        return status;
    }
    try
    {
        auto replacement = Impl{owner.source, owner.relation, limits};
        auto& nextPrevious = replacement.states[1 - owner.nextState];
        if (owner.previous.view.nodeCount)
        {
            std::copy_n(owner.previous.view.nodes, owner.previous.view.nodeCount, nextPrevious.nodes.data());
            std::copy_n(owner.particles.data(), owner.previous.view.nodeCount, replacement.particles.data());
        }
        if (owner.previous.view.edgeCount)
        {
            std::copy_n(owner.previous.view.edges, owner.previous.view.edgeCount, nextPrevious.edges.data());
        }
        if (owner.previous.tailCount)
        {
            std::copy_n(owner.previous.tails, owner.previous.tailCount, nextPrevious.tails.data());
        }
        if (owner.counts.paths)
        {
            std::copy_n(owner.ranges.data(), owner.counts.paths, replacement.ranges.data());
        }
        if (owner.counts.vertices)
        {
            std::copy_n(owner.vertices.data(), owner.counts.vertices, replacement.vertices.data());
        }
        if (owner.counts.indices)
        {
            std::copy_n(owner.indices.data(), owner.counts.indices, replacement.indices.data());
        }
        if (owner.profileKeyCount)
        {
            std::copy_n(owner.profileKeys.data(), owner.profileKeyCount, replacement.profileKeys.data());
        }
        using std::swap;
        swap(owner.journal, replacement.journal);
        swap(owner.capturedNodes, replacement.capturedNodes);
        swap(owner.events, replacement.events);
        swap(owner.states[0], replacement.states[0]);
        swap(owner.states[1], replacement.states[1]);
        swap(owner.particles, replacement.particles);
        swap(owner.styleScratch, replacement.styleScratch);
        swap(owner.styles, replacement.styles);
        swap(owner.pathNodes, replacement.pathNodes);
        swap(owner.pathEdges, replacement.pathEdges);
        swap(owner.queue, replacement.queue);
        swap(owner.pathIndices, replacement.pathIndices);
        swap(owner.paths, replacement.paths);
        swap(owner.points, replacement.points);
        swap(owner.preparedPoints, replacement.preparedPoints);
        swap(owner.profileKeys, replacement.profileKeys);
        swap(owner.candidateKeys, replacement.candidateKeys);
        swap(owner.ranges, replacement.ranges);
        swap(owner.vertices, replacement.vertices);
        swap(owner.indices, replacement.indices);
        const auto& retained = owner.states[1 - owner.nextState];
        owner.previous.view.nodes = owner.previous.view.nodeCount ? retained.nodes.data() : nullptr;
        owner.previous.view.edges = owner.previous.view.edgeCount ? retained.edges.data() : nullptr;
        owner.previous.tails = owner.previous.tailCount ? retained.tails.data() : nullptr;
        if (owner.processed && !owner.published && owner.blocked == Result::InsufficientWork)
        {
            owner.geometryDirty = true;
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

Result CpuRibbonOwner::visit(CpuRibbonVisitor visitor, void* context) noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (!visitor)
    {
        return Result::InvalidArgument;
    }
    if (owner.terminal && owner.blocked == Result::CounterOverflow)
    {
        return owner.blocked;
    }
    if (!owner.published)
    {
        if (owner.processed)
        {
            auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
            const auto result = owner.source.validate(owner.epoch);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        return owner.blocked;
    }
    auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
    const auto result = owner.source.validate(owner.epoch);
    if (result != Result::Ok)
    {
        if (result != Result::Busy)
        {
            owner.published = false;
            owner.counts = {};
            owner.blocked = result;
        }
        return result;
    }
    const auto packet = CpuRibbonPacket{owner.domain, owner.epoch,
        owner.ranges.data(), owner.counts.paths, owner.vertices.data(), owner.counts.vertices,
        owner.indices.data(), owner.counts.indices, owner.geometryRevision, owner.geometryKey.effectTime,
        owner.geometryKey.mode};
    return visitor(context, packet);
}

Result CpuRibbonOwner::visitChain(CpuTopologyChainVisitor visitor, void* context) noexcept
{
    auto& owner = *impl_;
    if (owner.active)
    {
        return Result::Busy;
    }
    if (!visitor)
    {
        return Result::InvalidArgument;
    }
    if (owner.terminal)
    {
        return owner.blocked == Result::CounterOverflow ? owner.blocked : Result::NotReady;
    }
    if (!owner.processed)
    {
        return Result::NotReady;
    }
    auto guard = cpu_ribbon_owner_detail::Guard{owner.active};
    const auto status = owner.source.validate(owner.epoch);
    if (status != Result::Ok)
    {
        return status;
    }
    const auto frame = CpuTopologyChainFrame{owner.domain, owner.epoch, owner.previous.view,
        owner.particles.data(), owner.previous.view.nodeCount, owner.geometryKey.effectTime, owner.relation};
    return visitor(context, frame);
}

Result CpuRibbonOwner::retire() noexcept
{
    if (impl_->active)
    {
        return Result::Busy;
    }
    impl_->terminal = true;
    impl_->published = false;
    impl_->processed = false;
    impl_->counts = {};
    impl_->blocked = Result::InvalidHandle;
    impl_->trail.reset();
    impl_->trailScratch.reset();
    auto result = Result::Ok;
    if (impl_->ownedSource)
    {
        result = impl_->ownedSource->release();
        impl_->ownedSource.reset();
    }
    return result;
}

RibbonDiagnostic CpuRibbonOwner::ribbonDiagnostic() const noexcept { return impl_->diagnostic; }
PathDiagnostic CpuRibbonOwner::pathDiagnostic() const noexcept { return impl_->pathDiagnostic; }
RibbonProfileDiagnostic CpuRibbonOwner::profileDiagnostic() const noexcept { return impl_->profileDiagnostic; }
CpuRibbonCapacityDiagnostic CpuRibbonOwner::capacityDiagnostic() const noexcept { return impl_->capacity; }

CpuRibbonLifetime::CpuRibbonLifetime(std::unique_ptr<CpuRibbonOwner> owner) noexcept
    : owner_(std::move(owner)) {}
CpuRibbonLifetime::~CpuRibbonLifetime() = default;

Result CpuRibbonLifetime::wrap(Result result, std::unique_ptr<CpuRibbonOwner> owner,
    std::shared_ptr<CpuRibbonLifetime>& out) noexcept
{
    if (result != Result::Ok)
    {
        return result;
    }
    try
    {
        out = std::shared_ptr<CpuRibbonLifetime>{new CpuRibbonLifetime(std::move(owner))};
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

Result CpuRibbonLifetime::createForHost(std::shared_ptr<SpawnableHost> host, SpawnableDebugTarget target,
    const std::uint8_t systemId[16], std::uint32_t relation, CpuRibbonLimits limits,
    std::shared_ptr<CpuRibbonLifetime>& out) noexcept
{
    if (out)
    {
        return Result::InvalidArgument;
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    const auto result = CpuRibbonOwner::createForHost(std::move(host), target, systemId, relation, limits, owner);
    return wrap(result, std::move(owner), out);
}

Result CpuRibbonLifetime::createForPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    SpawnableDebugTarget target, const std::uint8_t systemId[16], std::uint32_t relation,
    CpuRibbonLimits limits, std::shared_ptr<CpuRibbonLifetime>& out) noexcept
{
    if (out)
    {
        return Result::InvalidArgument;
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    const auto result = CpuRibbonOwner::createForPool(std::move(pool), lease, target, systemId, relation, limits, owner);
    return wrap(result, std::move(owner), out);
}

Result CpuRibbonLifetime::createUnmanagedForTesting(CpuRibbonSource& source, std::uint32_t relation,
    CpuRibbonLimits limits, std::shared_ptr<CpuRibbonLifetime>& out) noexcept
{
    if (out)
    {
        return Result::InvalidArgument;
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    const auto result = CpuRibbonOwner::createUnmanagedForTesting(source, relation, limits, owner);
    return wrap(result, std::move(owner), out);
}

CpuRibbonAttachment CpuRibbonLifetime::attach() noexcept { return CpuRibbonAttachment{weak_from_this()}; }
Result CpuRibbonLifetime::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept
{
    return owner_->update(widthScale, options, mode);
}
Result CpuRibbonLifetime::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling) noexcept
{
    return owner_->update(widthScale, options, mode, profile, sampling);
}
Result CpuRibbonLifetime::maintain() noexcept { return owner_->maintain(); }
Result CpuRibbonLifetime::retryGeometry() noexcept { return owner_->retryGeometry(); }
Result CpuRibbonLifetime::grow(CpuRibbonLimits limits) noexcept { return owner_->grow(limits); }
Result CpuRibbonLifetime::visit(CpuRibbonVisitor visitor, void* context) noexcept
{
    return owner_->visit(visitor, context);
}
Result CpuRibbonLifetime::visitChain(CpuTopologyChainVisitor visitor, void* context) noexcept
{
    return owner_->visitChain(visitor, context);
}
Result CpuRibbonLifetime::retire() noexcept { return owner_->retire(); }
CpuRibbonCapacityDiagnostic CpuRibbonLifetime::capacityDiagnostic() const noexcept
{
    return owner_->capacityDiagnostic();
}
RibbonProfileDiagnostic CpuRibbonLifetime::profileDiagnostic() const noexcept
{
    return owner_->profileDiagnostic();
}

CpuRibbonAttachment::CpuRibbonAttachment(std::weak_ptr<CpuRibbonLifetime> lifetime) noexcept
    : lifetime_(std::move(lifetime)) {}
void CpuRibbonAttachment::detach() noexcept { lifetime_.reset(); }
Result CpuRibbonAttachment::capacityDiagnostic(CpuRibbonCapacityDiagnostic& out) const noexcept
{
    out = {};
    auto lifetime = lifetime_.lock();
    if (!lifetime)
    {
        return Result::InvalidHandle;
    }
    out = lifetime->capacityDiagnostic();
    return Result::Ok;
}
Result CpuRibbonAttachment::profileDiagnostic(RibbonProfileDiagnostic& out) const noexcept
{
    out = RibbonProfileDiagnostic::None;
    auto lifetime = lifetime_.lock();
    if (!lifetime)
    {
        return Result::InvalidHandle;
    }
    out = lifetime->profileDiagnostic();
    return Result::Ok;
}
Result CpuRibbonAttachment::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept
{
    auto lifetime = lifetime_.lock();
    return lifetime ? lifetime->update(widthScale, options, mode) : Result::InvalidHandle;
}
Result CpuRibbonAttachment::update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
    RibbonProfile profile, RibbonProfileSampling sampling) noexcept
{
    auto lifetime = lifetime_.lock();
    return lifetime ? lifetime->update(widthScale, options, mode, profile, sampling) : Result::InvalidHandle;
}
Result CpuRibbonAttachment::retryGeometry() noexcept
{
    auto lifetime = lifetime_.lock();
    return lifetime ? lifetime->retryGeometry() : Result::InvalidHandle;
}
Result CpuRibbonAttachment::visit(CpuRibbonVisitor visitor, void* context) noexcept
{
    auto lifetime = lifetime_.lock();
    return lifetime ? lifetime->visit(visitor, context) : Result::InvalidHandle;
}
Result CpuRibbonAttachment::visitChain(CpuTopologyChainVisitor visitor, void* context) noexcept
{
    auto lifetime = lifetime_.lock();
    return lifetime ? lifetime->visitChain(visitor, context) : Result::InvalidHandle;
}

}
