#pragma once

#include "liberafx/LbCpuRibbonStyles.h"
#include "liberafx/LbCpuTopologyEvents.h"
#include "liberafx/LbSpawnableHostPool.h"
#include <memory>

namespace liberafx::topology {

// Unmanaged test seam only. It does not enforce host identity or lifetime.
// Production SpawnableHost integration must use CpuRibbonOwner::createForHost
// or createForPool, not a caller-implemented journal source.
class CpuRibbonSource {
public:
    virtual ~CpuRibbonSource() = default;
    virtual NodeRef domain() const noexcept = 0;
    virtual Result validateLifetime() noexcept = 0;
    virtual Result inspect(std::size_t& pendingEvents, std::size_t& liveNodes) noexcept = 0;
    // Test sources may implement only inspect; an unclassified error must
    // never be interpreted as a full host stream table.
    virtual Result inspectDetailed(CpuTopologyJournalInspection& inspection) noexcept
    {
        inspection = {};
        const auto result = inspect(inspection.pendingEvents, inspection.liveNodes);
        inspection.valid = result == Result::Ok;
        if (!inspection.valid)
        {
            inspection = {};
        }
        return result;
    }
    virtual Result capture(CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
        std::size_t& eventCount, Node* nodes, std::size_t nodeCapacity,
        std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept = 0;
    virtual Result readParticles(CpuParticleSnapshot* particles, std::size_t capacity,
        std::size_t expectedCount) noexcept = 0;
    // Called at the same serialized capture boundary, before commit.
    virtual Result readEffectTime(double& effectTime) noexcept = 0;
    virtual Result commit(std::uint64_t token) noexcept = 0;
    virtual Result abort(std::uint64_t token) noexcept = 0;
    virtual Result validate(std::uint64_t epoch) noexcept = 0;
};

class LIBRA_RUNTIME_CORE_API SpawnableCpuRibbonSource final : public CpuRibbonSource {
public:
    ~SpawnableCpuRibbonSource() override;
    NodeRef domain() const noexcept override;
    Result validateLifetime() noexcept override;
    Result inspect(std::size_t& pendingEvents, std::size_t& liveNodes) noexcept override;
    Result inspectDetailed(CpuTopologyJournalInspection& inspection) noexcept override;
    Result capture(CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
        std::size_t& eventCount, Node* nodes, std::size_t nodeCapacity,
        std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept override;
    Result readParticles(CpuParticleSnapshot* particles, std::size_t capacity,
        std::size_t expectedCount) noexcept override;
    Result readEffectTime(double& effectTime) noexcept override;
    Result commit(std::uint64_t token) noexcept override;
    Result abort(std::uint64_t token) noexcept override;
    Result validate(std::uint64_t epoch) noexcept override;
private:
    friend class CpuRibbonOwner;
    SpawnableCpuRibbonSource(std::shared_ptr<SpawnableHost> host,
        std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
        SpawnableDebugTarget target, const std::uint8_t systemId[16]) noexcept;
    Result resolve(SpawnableHost*& host) const noexcept;
    Result claim(SpawnableHost& host, const SpawnableDebugTarget& target,
        const std::uint8_t systemId[16], CpuTopologyCoordinator& coordinator) noexcept;
    Result release() noexcept;
    std::shared_ptr<SpawnableHost> host_;
    std::shared_ptr<SpawnableHostPool> pool_;
    SpawnableHostLease lease_{};
    SpawnableDebugTarget target_{};
    NodeRef domain_{};
    CpuTopologyCoordinator coordinator_{};
    std::uint64_t captureToken_ = 0;
    bool valid_ = false;
};

// All counts are hard bounds, allocated in create() or explicit grow(); no
// per-step allocation. Sequential nodes/edges/groups must cover peak intermediates,
// not merely final live particles. Path point/vertex/index bounds must cover
// every split strip. Cross mode and profile subdivisions must be included
// in these bounds; no fixed one-plane ratio is assumed. Size limits and memory
// budgets belong to the adapter.
struct CpuRibbonLimits final {
    std::size_t events = 0, nodes = 0, edges = 0, groups = 0;
    std::size_t paths = 0, pathIndices = 0, points = 0, vertices = 0, indices = 0;
    std::size_t profileKeys = 0, preparedPoints = 0;
};

enum class CpuRibbonCapacityCause : std::uint8_t {
    None, HostStreamTableFull, OwnerCapacity, Unknown, Unrepresentable
};
enum class CpuRibbonCapacityStage : std::uint8_t {
    None, Validate, Inspect, Preflight, Capture, Sequential, ParticleRead, Geometry, Commit
};
enum CpuRibbonShortage : std::uint32_t {
    CpuRibbonShortageEvents = 1u << 0, CpuRibbonShortageNodes = 1u << 1,
    CpuRibbonShortageEdges = 1u << 2, CpuRibbonShortageGroups = 1u << 3,
    CpuRibbonShortagePaths = 1u << 4, CpuRibbonShortagePathIndices = 1u << 5,
    CpuRibbonShortagePoints = 1u << 6, CpuRibbonShortageVertices = 1u << 7,
    CpuRibbonShortageIndices = 1u << 8, CpuRibbonShortageProfileKeys = 1u << 9,
    CpuRibbonShortagePreparedPoints = 1u << 10
};

// Snapshot of the last substantive update, not a reservation or live health
// check. Required counts are conservative for preflight; after profile
// geometry sizing they include exact observed output/prepared counts. A
// requiredComplete=false diagnosis covers only the current recovery stage;
// further shortages or invalid paths may be encountered on retry.
// Counts are valid only when their corresponding flag is true.
// streamsRequired is streamsUsed+1, or zero if it cannot be represented.
// Only OwnerCapacity with growRetrySafe and requiredValid permits a bounded
// grow/retry for this unchanged update; grow to componentwise max(available,
// required), and stop on failure or lack of progress. Unknown never authorizes
// grow; it may indicate a terminal host failure or an unexpected source error.
struct CpuRibbonCapacityDiagnostic final {
    CpuRibbonCapacityCause cause = CpuRibbonCapacityCause::None;
    CpuRibbonCapacityStage stage = CpuRibbonCapacityStage::None;
    std::uint32_t shortages = 0;
    CpuRibbonLimits available{}, required{};
    std::size_t pendingEvents = 0, liveNodes = 0;
    std::size_t streamsUsed = 0, streamCapacity = 0, streamsRequired = 0;
    bool countsValid = false, streamCountsValid = false, requiredValid = false;
    bool growRetrySafe = false, requiredComplete = true;
    // First path whose preparation failed, not necessarily the longest.
    std::size_t firstRequiredPreparedPoints = 0;
};

// A synchronous, borrowed CPU packet, shared by all Draws using exactly this
// widthScale, plane mode/options and coordinate space. Indices are global; use
// baseVertex=0. Materials, transform, custom channels and GPU resources are
// deliberately not encoded. This is not a GPU retirement or render queue.
struct CpuRibbonPacket final {
    NodeRef domain{};
    std::uint64_t epoch = 0;
    const RibbonPath* paths = nullptr;
    std::size_t pathCount = 0;
    const LibraSpriteVertex* vertices = nullptr;
    std::size_t vertexCount = 0;
    const std::uint32_t* indices = nullptr;
    std::size_t indexCount = 0;
    // Revision is local to this owner lifetime, not a global ID or a license
    // to retain the packet. effectTime is the captured root effect clock.
    std::uint64_t geometryRevision = 0;
    double effectTime = 0;
    RibbonMode mode = RibbonMode::Single;
};
using CpuRibbonVisitor = Result (*)(void* context, const CpuRibbonPacket& packet) noexcept;

// Borrowed, same-capture sequential Chain topology and complete particle
// snapshot. Particles are in CPU active order, NOT necessarily NodeRef order.
// domain has particle=0; each particle ID is local to this exact domain.
// Even when Trail is configured this is the Chain state, not Trail history.
// This does not imply a renderer attribute mapping or material binding.
struct CpuTopologyChainFrame final {
    NodeRef domain{};
    std::uint64_t epoch = 0;
    View chain{};
    const CpuParticleSnapshot* particles = nullptr;
    std::size_t particleCount = 0;
    double effectTime = 0;
    std::uint32_t relation = 0;
};
using CpuTopologyChainVisitor = Result (*)(void* context, const CpuTopologyChainFrame& frame) noexcept;

// Strict host factories claim a single coordinator before any journal drain.
// All Draws share this owner, never a second owner or independently drained
// history. Unused reservations are released on construction failure or
// teardown; a used coordinator's teardown fails the live host closed.
// update() captures once per epoch, then converts,
// updates sequential state, reads same-boundary particle
// styles, builds geometry and commits before publication. Another update in
// the same epoch with identical published geometry inputs is a no-op; changed width,
// mode or plane options rebuild from the retained snapshot without draining again.
// Successful rebuilds change geometryRevision even within the same epoch.
// All Draws for a submission must visit the same owner revision. Rebuild
// failures suppress that packet but retain committed topology for retry.
// Current point width is each particle's size[0] times widthScale. An
// opt-in static distance curve and sampling are copied into bounded owner
// storage; a dynamically time-varying distance profile is not implemented.
//
// The owner cannot revoke already-submitted or asynchronously queued commands.
// visit() validates immediately before invoking a synchronous, non-reentrant
// visitor on the owner thread. The packet and pointers expire when the visitor
// returns: copy into adapter-owned storage if needed, and implement actual
// queue cancellation, retirement, render-thread synchronization and GPU fence
// handling before using this for asynchronous rendering. No engine submission
// is implemented here.
//
// A geometry build failure or invalid style value commits valid topology history
// but publishes no packet; a different geometry input in the same epoch or a
// later epoch can try again. Invalid width, mode, plane or profile suppresses
// the packet; corrected inputs rebuild even an identical previously published
// key from the retained snapshot in the same epoch. Reentrant Busy cannot
// mutate an in-progress operation. After publishing the last revision, the
// next update, even with an identical key, permanently closes the owner with
// CounterOverflow; a previously used host claim is abandoned fail-closed. A
// snapshot identity mismatch or earlier post-capture failure aborts and makes
// this owner terminal. SpawnableHost
// abort also marks the entire host NotReady, affecting all systems and reads.
// grow() preserves the same coordinator and sequential history and is not
// allowed during update/visit. Its caller must enforce a memory budget.
// Before capture, source Busy is retryable and suppresses old packets.
// Scope retirement, reset, host failure and epoch changes are checked at each
// visit. The factory retains the host or pool; on pool release/reset the old
// lease becomes invalid and the owner must be retired and replaced. A host or
// pool must also be kept alive independently throughout each host operation.
// Owner operations and destruction must be serialized on that host's owner/
// job thread. Never destroy the owner from its own update/visitor callback.
// Destroy adapter-owned copies/resources on every invalidation.
enum class CpuTopologyKind : std::uint32_t {
    Chain = 1,
    Trail = 2,
    Spatial = 3,
    ShortestPath = 4,
    NeighborPropagation = 5,
};

struct CpuTopologyConfig final {
    CpuTopologyKind kind = CpuTopologyKind::Chain;
    std::size_t maxParticles = 0;
    std::size_t maxPoints = 0;
    double minDistance = 0.0;
    double radius = 100.0;
    std::size_t maxNeighbors = 4;
    std::size_t budget = 1024;
    double maxDistance = 500.0;
    Metric metric = Metric::Hops;
    Falloff falloff = Falloff::Linear;
    Aggregate aggregate = Aggregate::Average;
    bool includeSelf = true;
    std::size_t passes = 1;
    double blendWeight = 0.5;
};

inline constexpr std::uint32_t cpuTopologyMaterialSlotBase = 900000;
enum class CpuTopologyOutputSlot : std::uint32_t {
    PathPosition = 0,
    PathIndex = 1,
    TrailAge = 2,
    SpatialNeighborCount = 3,
    SpatialNearestDistance = 4,
    ShortestPathDistance = 5,
    ShortestPathInfluence = 6,
    ShortestPathReachable = 7,
    PropagationValue = 8,
    PropagationNeighborCount = 9,
    Count = 10,
};

class LIBRA_RUNTIME_CORE_API CpuRibbonOwner final {
public:
    static Result createForHost(std::shared_ptr<SpawnableHost> host, SpawnableDebugTarget target,
        const std::uint8_t systemId[16], std::uint32_t relation,
        CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept;
    static Result createForPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
        SpawnableDebugTarget target, const std::uint8_t systemId[16], std::uint32_t relation,
        CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept;
    // Test doubles only: no uniqueness, abandonment or host lifetime safety.
    static Result createUnmanagedForTesting(CpuRibbonSource& source, std::uint32_t relation,
        CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept;
    // Test seam only: exercise revision exhaustion without 2^64 rebuilds.
    static Result createUnmanagedForTesting(CpuRibbonSource& source, std::uint32_t relation,
        CpuRibbonLimits limits, std::uint64_t initialRevision, std::unique_ptr<CpuRibbonOwner>& out) noexcept;
    ~CpuRibbonOwner();
    // Private experimental opt-in before the first capture. Retains actual
    // per-particle snapshots, not the sequential Chain topology. A fixed
    // capacity failure stops the caller; dynamic grow is not supported.
    Result configureTopology(const CpuTopologyConfig& config) noexcept;
    Result configureTrail(std::size_t maxParticles, std::size_t maxPoints, double minDistance) noexcept;
    Result configureSpatial(double radius, std::size_t maxNeighbors, std::size_t budget) noexcept;
    CpuRibbonOwner(const CpuRibbonOwner&) = delete;
    CpuRibbonOwner& operator=(const CpuRibbonOwner&) = delete;

    Result update(double widthScale, const LibraFlexiblePlaneOptions& options) noexcept;
    // The existing two-argument overload selects Single.
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept;
    // Keys are borrowed only during this call and copied into bounded owner
    // storage before validation when they fit. An oversized profile is
    // validated in caller storage before the capacity diagnostic; caller must
    // keep the inputs immutable until return in either case. Sampling's
    // effectTime is validated but ignored: the retained host effect time is
    // passed to the static evaluator, which currently does not use it.
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling) noexcept;
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave) noexcept;
    // Playback-owned, synchronous journal/topology maintenance with no
    // geometry or renderer settings. Captures at most once per epoch. After a
    // new capture no packet is published until update() builds from the
    // retained same-epoch snapshot. A successful same-epoch no-op preserves
    // the current state; source Busy suppresses a previously published packet.
    // A later successful maintain does not rebuild it: update must do so.
    // Reentrant Busy does not mutate the in-progress operation. NotReady may
    // also mean a terminal commit failure, not merely temporary unavailability.
    // It does not enumerate scopes or schedule itself; the adapter must call
    // it for every live scope/system before its next simulation boundary.
    Result maintain() noexcept;
    // Retry a committed geometry capacity failure using retained inputs after
    // grow, only while the same host epoch is valid. Never captures again.
    Result retryGeometry() noexcept;
    // Atomically increase capacities only. At peak both old and new storage
    // coexist; on allocation failure the old state and packet remain intact.
    // Retained geometry borrows expire at visitor return, not at grow().
    Result grow(CpuRibbonLimits limits) noexcept;
    Result visit(CpuRibbonVisitor visitor, void* context) noexcept;
    Result applyTopologyMaterial(const CpuParticleSnapshot* particles, LibraParticleMaterialValues* values,
        std::size_t count, const std::uint32_t* customSlots, std::size_t slotCount) const noexcept;
    // Exposes the same committed Chain to multiple synchronous consumers
    // without draining another journal or constructing renderer geometry.
    // Requires a successful maintain/update in the current host epoch;
    // validates lifetime/epoch immediately before the non-reentrant callback.
    // All pointers expire on callback return, including on an error. Serialize
    // against every host operation and do not destroy this owner in callback.
    // A caller mapping attributes must align IDs/domain and snapshot positions
    // (e.g. alignCpuRibbonStyles), supply its own bounded operation workspace,
    // and discard all results on failure or subsequent epoch/scope invalidation.
    // This callback neither submits nor retires any engine/GPU resources.
    Result visitChain(CpuTopologyChainVisitor visitor, void* context) noexcept;
    Result retire() noexcept;
    RibbonDiagnostic ribbonDiagnostic() const noexcept;
    PathDiagnostic pathDiagnostic() const noexcept;
    RibbonProfileDiagnostic profileDiagnostic() const noexcept;
    CpuRibbonCapacityDiagnostic capacityDiagnostic() const noexcept;
private:
    friend class CpuRibbonPlayback;
    struct Impl;
    SpawnableCpuRibbonSource* sourceForPlayback() noexcept;
    explicit CpuRibbonOwner(std::unique_ptr<Impl> impl) noexcept;
    // Private playback slots own all buffers before a scope exists. They are
    // never exposed as attachments and are rebound only after retirement.
    static Result createPreparedForPlayback(std::uint32_t relation, CpuRibbonLimits limits,
        std::unique_ptr<CpuRibbonOwner>& out) noexcept;
    Result bindForPlayback(std::shared_ptr<SpawnableHost> host,
        std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
        SpawnableDebugTarget target, const std::uint8_t systemId[16]) noexcept;
    Result releaseForPlayback() noexcept;
    Result preflightForPlayback(bool& needsCapture, CpuTopologyJournalInspection& inspection) noexcept;
    static Result createOwned(std::unique_ptr<SpawnableCpuRibbonSource> source, std::uint32_t relation,
        CpuRibbonLimits limits, std::unique_ptr<CpuRibbonOwner>& out) noexcept;
    Result updateImpl(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        const RibbonProfile* profile, RibbonProfileSampling sampling, bool topologyOnly = false,
        const RibbonWidthWave* wave = nullptr) noexcept;
    std::unique_ptr<Impl> impl_;
};

class CpuRibbonAttachment;

// Scope/system lifetime owner. The host adapter must retain one strong
// reference for the entire scope/system lifetime, even with no renderer.
// Renderer attachments are weak and never own or abandon the coordinator.
// The strict host claim rejects another lifetime for the same scope/system.
// All calls, attachment destruction and scope teardown are serialized on the
// host owner/job thread. Hold an independent lifetime reference across a call.
class LIBRA_RUNTIME_CORE_API CpuRibbonLifetime final :
    public std::enable_shared_from_this<CpuRibbonLifetime> {
public:
    static Result createForHost(std::shared_ptr<SpawnableHost> host, SpawnableDebugTarget target,
        const std::uint8_t systemId[16], std::uint32_t relation, CpuRibbonLimits limits,
        std::shared_ptr<CpuRibbonLifetime>& out) noexcept;
    static Result createForPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
        SpawnableDebugTarget target, const std::uint8_t systemId[16], std::uint32_t relation,
        CpuRibbonLimits limits, std::shared_ptr<CpuRibbonLifetime>& out) noexcept;
    static Result createUnmanagedForTesting(CpuRibbonSource& source, std::uint32_t relation,
        CpuRibbonLimits limits, std::shared_ptr<CpuRibbonLifetime>& out) noexcept;
    ~CpuRibbonLifetime();
    CpuRibbonLifetime(const CpuRibbonLifetime&) = delete;
    CpuRibbonLifetime& operator=(const CpuRibbonLifetime&) = delete;

    CpuRibbonAttachment attach() noexcept;
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept;
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling) noexcept;
    Result maintain() noexcept;
    Result retryGeometry() noexcept;
    Result grow(CpuRibbonLimits limits) noexcept;
    Result visit(CpuRibbonVisitor visitor, void* context) noexcept;
    Result visitChain(CpuTopologyChainVisitor visitor, void* context) noexcept;
    Result retire() noexcept;
    CpuRibbonCapacityDiagnostic capacityDiagnostic() const noexcept;
    RibbonProfileDiagnostic profileDiagnostic() const noexcept;
private:
    explicit CpuRibbonLifetime(std::unique_ptr<CpuRibbonOwner> owner) noexcept;
    static Result wrap(Result result, std::unique_ptr<CpuRibbonOwner> owner,
        std::shared_ptr<CpuRibbonLifetime>& out) noexcept;
    std::unique_ptr<CpuRibbonOwner> owner_;
};

// Weak renderer-facing handle; dropping or detaching it does not affect the
// history owner. Expired handles return InvalidHandle. Adapters must discard
// their own previously submitted GPU resources on detach/invalidation.
class LIBRA_RUNTIME_CORE_API CpuRibbonAttachment final {
public:
    CpuRibbonAttachment() noexcept = default;
    void detach() noexcept;
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept;
    Result update(double widthScale, const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling) noexcept;
    Result retryGeometry() noexcept;
    Result visit(CpuRibbonVisitor visitor, void* context) noexcept;
    Result visitChain(CpuTopologyChainVisitor visitor, void* context) noexcept;
    // Expired attachments return InvalidHandle and clear the output.
    Result capacityDiagnostic(CpuRibbonCapacityDiagnostic& out) const noexcept;
    Result profileDiagnostic(RibbonProfileDiagnostic& out) const noexcept;
private:
    friend class CpuRibbonLifetime;
    explicit CpuRibbonAttachment(std::weak_ptr<CpuRibbonLifetime> lifetime) noexcept;
    std::weak_ptr<CpuRibbonLifetime> lifetime_;
};

}
