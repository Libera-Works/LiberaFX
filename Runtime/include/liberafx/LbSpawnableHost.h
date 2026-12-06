#pragma once

#include "liberafx/LbCoordinateBasis.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbCustomNodePolicy.h"
#include "liberafx/LbGeneratorPool.h"
#include "liberafx/LbNamedIo.h"
#include "liberafx/LbSpawnablePackage.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx {
namespace world_field { class Frame; }

namespace host { struct ParameterDeltaUpdate; }
namespace topology { class CpuRibbonPlayback; class SpawnableCpuRibbonSource; }

enum class SpawnableHostEventKind : std::uint8_t {
    Spawn = 1, Stop = 2, Destroy = 3, Signal = 4, ForceTerminated = 5
};

enum class SpawnableScopeKind : std::uint8_t { Effect, Instance };
struct SpawnableScope final {
    SpawnableScopeKind kind = SpawnableScopeKind::Effect;
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
};
struct SpawnableDebugTarget final {
    std::uint64_t hostGeneration = 0;
    SpawnableScope scope{};
};
struct SpawnableCpuTopologyStream final {
    SpawnableDebugTarget target{};
    std::uint8_t systemId[16]{};
};

// Opaque bearer identity, valid only for the originating host generation and
// scope/system. Copy only to trusted consumers of the same coordinator.
struct CpuTopologyCoordinator final {
    std::uint64_t hostGeneration = 0;
    std::uint64_t serial = 0;
};

struct CpuTopologyJournalInspection final {
    std::size_t pendingEvents = 0, liveNodes = 0;
    std::size_t streamsUsed = 0, streamCapacity = 0;
    bool valid = false, streamCountsValid = false, streamTableFull = false;
};

struct SpawnableHostEvent final {
    SpawnableHostEventKind kind{};
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
    double time = 0;
    std::uint64_t seed = 0;
    std::uint8_t signalNodeId[16]{};
};

struct SpawnableHostOptions final {
    std::size_t maxActivePerTemplate = 32;
    std::size_t memoryBudgetBytesPerTemplate = 4 * 1024 * 1024;
    std::size_t eventCapacity = 128;
    std::size_t instructionBudget = 10000;
    // Disable for interpreter comparisons; unsupported stages always use the VM.
    bool cpuParticleBatching = true;
    std::vector<CustomNodePolicy> customNodePolicies;
    // Reserve this many lifecycle events for every CPU system in each
    // simulation world. Disabled by default; zero capacity is allowed and
    // fails closed on the first event. An empty world enables successfully;
    // capture of a nonexistent system returns InvalidHandle.
    // Approximate storage per world is system count * capacity *
    // sizeof(CpuParticleLifecycleEvent), plus vector/allocator overhead.
    // Add root and all concurrent child worlds, and every prepared child
    // world in every pool slot to the budget. A separate bounded stream table
    // reserves cpuTopologyMaxStreamsPerEpoch entries per host (scope/system
    // identity and bookkeeping per entry). Root and prepared-world
    // reservations are acquired before playback and retained until host
    // destruction; ordinary child reservations last until scope retirement.
    // Every system is journaled, including systems without a Draw. Its
    // coordinator must drain often enough or the bounded journal fails closed.
    bool cpuTopologyJournal = false;
    std::size_t cpuTopologyJournalCapacityPerSystem = 0;
    std::size_t cpuTopologyMaxStreamsPerEpoch = 128;
    // Opt in to lifetime-exclusive journal coordination. Requires the journal.
    // Fixed host-owned table: one entry per simultaneously live claimed
    // scope/system, including systems without a Draw. A retired scope's slot
    // is reclaimed lazily on the next claim. Zero capacity is allowed; a
    // valid claim returns InsufficientWork without failing the host.
    // Reservation is per host, including each prepared pool slot; allocated at
    // construction and retained until destruction. Approximate bytes per host
    // are capacity times (SpawnableDebugTarget + 16 UUID bytes + uint64 serial
    // + capture state + padding), plus allocator/vector overhead. In strict mode only the
    // coordinator overloads below can capture, acknowledge or validate.
    bool cpuTopologyRequireCoordinator = false;
    std::size_t cpuTopologyMaxCoordinators = 128;
};
struct EffectTimeSnapshot final {
    double realTime = 0, effectTime = 0, realDelta = 0, effectDelta = 0, timeScale = 1;
};

// Owner-thread lifecycle and routing host for one engine-neutral package.
// Rendering and engine object operations remain the adapter's responsibility.
// Ordinary calls are owner-thread only, never concurrent. EffectWorld may hand
// an eligible host exclusively to a joined worker lane between input/publication
// boundaries. Standalone evaluation jobs are inline;
// reentrant lifecycle calls return Busy without freeing work. Submit force before
// advance/notifications for same-tick priority. Already executed side effects
// cannot be undone. Force discards queued target events before publishing its
// own cleanup notice; the adapter must invalidate matching render snapshots.
class LIBRA_RUNTIME_CORE_API SpawnableHost final {
public:
    static Result create(SpawnablePackage package, const SpawnableHostOptions& options,
                         std::unique_ptr<SpawnableHost>& out);
    // Descriptors are copied. Callback code and contexts must outlive the host.
    static Result create(SpawnablePackage package, const SpawnableHostOptions& options,
                         const CustomNodeDescriptor* registry, std::size_t registryCount,
                         std::unique_ptr<SpawnableHost>& out);
    ~SpawnableHost();
    SpawnableHost(const SpawnableHost&) = delete;
    SpawnableHost& operator=(const SpawnableHost&) = delete;

    Result advance(double time, double frameDelta);
    // advance receives monotonic unscaled elapsed time and unscaled frame delta.
    // Changing the ratio affects only future intervals, never elapsed history.
    Result setTimeScale(double ratio);
    EffectTimeSnapshot timeSnapshot() const noexcept;
    Result dispatchSignal(const std::uint8_t nodeId[16]);
    Result fireGameSignal(const char* name);
    Result setGameProperty(const char* name, const double* values, std::size_t width);
    Result setInstanceProperty(const SpawnableDebugTarget& target, const char* name,
                               const double* values, std::size_t width);
    Result instanceProperty(const SpawnableDebugTarget& target, const char* name,
                            double values[16], std::uint8_t& width);
    Result fireInstanceSignal(const SpawnableDebugTarget& target, const char* name);
    Result instancePortName(const std::uint8_t containerId[16], std::size_t index,
                            const char*& name) const noexcept;
    Result setOwnerMatrix(const double* values, std::size_t width);
    // World Field (#82 W2): where this effect sits in the shared world, as a
    // row-major 4x4 effect-to-world transform in host coordinates. Identity by
    // default. An EffectWorld reads it at the start of each advance.
    Result setWorldMatrix(const double* values, std::size_t width);
    // EffectWorld use only: owner thread, before any host of the frame runs.
    void captureWorldFields(world_field::Frame& frame) const;
    void bindWorldFields(world_field::Frame* frame);
    [[nodiscard]] auto usesWorldFields() const noexcept -> bool;
    Result setCoordinateBasis(const CoordinateBasis& basis);
    CoordinateBasis coordinateBasis() const noexcept;
    Result setGameSpatialProperty(const char* name, SpatialValueKind kind, const double* values, std::size_t width);
    Result setHostQuality(const HostQualitySnapshot& snapshot);
    Result setNodeParameter(const std::uint8_t containerId[16], const std::uint8_t nodeId[16],
                            std::uint32_t inputSlot, std::uint32_t component,
                            bool isInt32, std::int32_t intValue, double floatValue);
    Result setNodeParameters(const host::ParameterDeltaUpdate* updates, std::size_t count);
    Result requestNaturalEnd();
    Result stop();
    // Notification only: nodeId is an explicit user-authored signal entry.
    // Every call is a separate arrival; no fixed immediate/boundary End policy,
    // rootEnding, lifetime change or automatic Destroy is attached to it.
    Result notifyEndRequest(const SpawnableScope& scope, const std::uint8_t nodeId[16]);
    // Effect covers root, all child pools, pending spawns and continuations.
    // Instance covers (containerId,instanceId) and its dynamically owned
    // descendant subtree, including deferred signals, CPU worlds and queued
    // spawns. Sibling instances and Destroy-route targets remain unaffected.
    // Per-descendant cleanup notices are retained beyond eventCapacity.
    // Issued, retired targets and duplicate requests succeed without replay.
    Result forceTerminate(const SpawnableScope& scope);
    // Only at an owner/job boundary. Scope Effect means root only here.
    Result debugTarget(const SpawnableScope& scope, SpawnableDebugTarget& out) noexcept;
    Result setDebugHooks(const SpawnableDebugTarget& target, const ExecutionDebugHooks& hooks) noexcept;
    std::uint64_t debugGeneration() const noexcept;
    // Snapshot of live CPU journal scope/system identities at this boundary;
    // scopes both born and retired during an operation are not a lifecycle log. The
    // strict journal-retirement hold is experimental: it does not yet preserve
    // natural child Destroy/route time or ordering, and must not be exposed as
    // a completed playback integration. See CPU-RIBBON-OWNER.txt.
    // caller must serialize every host operation and worker at the same owner
    // boundary. No callbacks and no allocation. On insufficient capacity,
    // written=0, required is the full count and output remains unchanged.
    // Output, written and required must not overlap. This is not a reservation.
    Result cpuTopologyStreams(SpawnableCpuTopologyStream* output, std::size_t capacity,
        std::size_t& written, std::size_t& required) const noexcept;
    bool supportsWorkerExecution() const noexcept;
    bool supportsPoolReuse() const noexcept;
    bool supportsSharedExecution() const noexcept;
    bool supportsParallelPreparation() const noexcept;
    std::size_t simulationWorkEstimate() const noexcept;

    Result rootValue(const std::uint8_t nodeId[16], double out[4],
                     std::uint8_t& width) const;
    Result childValue(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                      const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) const;
    // Effect time after which the scope creates no new particles, or +infinity
    // while no end is known. Root: natural end request/expiry, stop or finish.
    // Child: its Life Time deadline (it may still drain before Destroy), or the
    // root stop/finish time; a root natural end alone does not close children.
    // Released or unknown child scopes return InvalidHandle. Adapters emit only
    // for the part of a frame before this time and must not sample emission
    // inputs (rate, burst) for a frame that starts at or after it.
    Result scopeEmissionEnd(const SpawnableScope& scope, double& endTime) const;
    bool popEvent(SpawnableHostEvent& out) noexcept;
    bool popGameIoEvent(NamedIoEvent& out) noexcept;
    std::size_t activeCount() const noexcept;
    bool rootFinished() const noexcept;
    bool hasCpuParticleEvents() const noexcept;
    const SpawnablePackage& package() const noexcept;
    Result cpuParticleCount(const std::uint8_t systemId[16], std::size_t& out) const noexcept;
    Result cpuParticleAt(const std::uint8_t systemId[16], std::size_t index, CpuParticleSnapshot& out) const noexcept;
    Result cpuParticleTiming(const SpawnableScope& scope, const std::uint8_t systemId[16],
        std::size_t index, CpuParticleTiming& out) const noexcept;
    Result cpuParticleRead(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept;
    // Owner-thread/job-boundary only. The target must still identify this
    // current host generation and an existing CPU scope/system. Like
    // cpuParticleRead, this can read a retained world before start, after root
    // finish or while a child retires; stop/force can clear or remove worlds.
    // Stale generations and absent scopes/systems return InvalidHandle.
    // debugTarget() has stricter debugger lifecycle rules; alternatively form
    // a target from debugGeneration() and the desired SpawnableScope.
    // See CpuParticleWorld::topologySnapshot for buffer and position semantics.
    // Output and any resulting edges belong to the caller. Discard them on
    // reset/release or scope retirement; after another simulation step they are
    // historical and must be rebound against a fresh snapshot before use.
    Result cpuTopologySnapshot(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        topology::Node* nodes, std::size_t capacity, std::size_t& written) const noexcept;
    // One coordinator per scope/system drains the complete journal and shares
    // its resulting immutable topology with all Draws. Do not drain separately
    // for individual Draws. The snapshot and events are from one owner/job
    // boundary; buffers and counts must be caller-owned and non-overlapping.
    // InsufficientWork from too-small capture buffers does not drain or latch;
    // retry with larger buffers. Stream-table exhaustion does not drain or
    // latch; retry after the next epoch. Actual journal overflow latches
    // InsufficientWork for all consumers. On failure counts, epoch and token
    // are zero; buffer contents are unspecified. Preserve a drained batch
    // and snapshot until updateSequential commits, including capacity retries;
    // then acknowledge that exact token with commitCpuTopologyJournal. Only one
    // capture may be outstanding per host and simulation is Busy until commit.
    // An unrecoverable update must be aborted; abort invalidates the entire
    // host's topology and requires a new host lifetime.
    // Force-terminating any child during an outstanding capture cancels the
    // token and permanently invalidates the entire host topology, even when
    // that child is unrelated to the captured scope. An existing host failure
    // also cancels the pending token; commit/abort report that failure.
    // A scope/system may be captured only once per epoch, so separate Draws
    // cannot silently drain the same history twice. The bounded stream table
    // rejects additional distinct systems before consuming their journals.
    // Before every submission, *each* consumer must validate the capture's
    // epoch. Busy is not permission to submit. Any other non-Ok result
    // invalidates old geometry; retired scopes are terminal InvalidHandle.
    // A later operation may invalidate even an otherwise unchanged scope.
    // Validation can latch a world failure and cancel a pending token; it is
    // non-const. These functions are owner-thread/job-boundary only, not
    // thread-safe, and do not submit.
    Result captureCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuParticleLifecycleEvent* events, std::size_t eventCapacity, std::size_t& eventCount,
        topology::Node* nodes, std::size_t nodeCapacity, std::size_t& nodeCount,
        std::uint64_t& epoch, std::uint64_t& token) noexcept;
    Result commitCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        std::uint64_t token) noexcept;
    Result abortCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        std::uint64_t token) noexcept;
    Result validateCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        std::uint64_t epoch) noexcept;
    // Strict coordinator mode is selected at host construction. Claim before
    // capture; only one claim may exist per scope/system. A reservation that
    // has never started capture may be abandoned and claimed again. Returned
    // identities are unique within the host generation; a released token is
    // never revived. A duplicate claim or incorrect/unclaimed coordinator is
    // InvalidHandle without disturbing the current owner.
    // While any capture is outstanding, claim returns Busy. A full table
    // returns retryable InsufficientWork without latching; serial exhaustion
    // latches an error for the whole host. A short
    // capture remains retryable and does not drain. The same coordinator is
    // shared by Draws for validate, never used for multiple independent drains.
    // In strict mode, input/clock/quality/parameter/debug-hook changes return
    // Busy while a capture token is outstanding. They also reject reentrant
    // changes during a host operation. Stop and force remain explicit
    // cancellation paths. Those strict input methods also reserve against
    // EffectWorld and private CPU playback. This is not a general Host lock:
    // journal operations, getters, event consumers, borrowed references and
    // renderer resources still require external exclusive serialization.
    // Abandon before capture starts releases only that reservation, including
    // while another scope has a pending capture. Retryable preflight errors
    // (e.g. short buffers) have not started capture. Once capture passes
    // preflight and starts snapshot/drain, even an empty or committed capture
    // cannot be replaced: abandoning it permanently latches NotReady host-wide
    // and cancels any in-flight capture, including in a different scope.
    // Partial capture failures already latch their error host-wide.
    // On host failure the failure wins and pending captures are invalidated.
    // Stop, force and scope retirement invalidate affected targets. A pool
    // reset invalidates the host generation after obtaining a new generation
    // and before changing any world, even if a later reset step fails. A Busy,
    // unsupported or generation-exhausted reset returns before that point.
    // Discard caller state on every reset attempt. The bounded table reclaims
    // retired scopes on the next claim; stop and force also clean affected
    // identities. Abandon of an unclaimed, released or retired token returns
    // InvalidHandle unless an already-latched host failure takes precedence.
    // This bearer API cannot detect a caller silently dropping its identity:
    // the owner must explicitly abandon before dropping a live coordinator.
    // Owner-thread/job-boundary only; no concurrent host or token access.
    Result claimCpuTopologyCoordinator(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator& coordinator) noexcept;
    Result abandonCpuTopologyCoordinator(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator) noexcept;
    // RAII owner teardown only, on the serialized host owner/job thread.
    // Like abandon, but also accepts a same-thread reentrant teardown during a
    // host operation: unused slots are deferred for reclamation, and a used
    // slot immediately latches host-wide NotReady (pending capture cleanup is
    // deferred). No callbacks or allocations occur. Keep the host alive for
    // the entire host operation, independently of the object being destroyed.
    Result releaseCpuTopologyCoordinatorForOwner(const SpawnableDebugTarget& target,
        const std::uint8_t systemId[16], CpuTopologyCoordinator coordinator) noexcept;
    // Validate a strict lifetime independent of its captured epoch. Busy
    // while host execution or any capture is in progress.
    Result validateCpuTopologyCoordinator(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator) noexcept;
    // Non-destructive owner-thread capacity preflight. Returns pending events
    // and current live nodes into distinct outputs; does not reserve a
    // capture or consume history.
    // Caller must serialize preflight and capture at the same job boundary.
    Result inspectCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::size_t& pendingEvents, std::size_t& liveNodes) noexcept;
    // On Ok or a proven full stream table, valid is true and all counts are
    // populated. Full returns InsufficientWork without consuming history.
    // On every other error the output is cleared, including a host failure
    // that happens to have the same InsufficientWork result.
    Result inspectCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, CpuTopologyJournalInspection& inspection) noexcept;
    Result captureCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
        std::size_t& eventCount, topology::Node* nodes, std::size_t nodeCapacity,
        std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept;
    Result commitCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token) noexcept;
    Result abortCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token) noexcept;
    Result validateCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t epoch) noexcept;
    Result cpuParticleReadMaterial(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        LibraParticleMaterialValues* values, std::size_t capacity, std::size_t& written,
        const std::uint32_t* customSlots = nullptr) const noexcept;
    Result cpuParticleReadMaterialCustom(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        const std::uint32_t* slots, std::size_t slotCount, float* values,
        std::size_t capacity, std::size_t& written) const noexcept;
    // Render Graph inputs of a scope's CPU particles (CpuParticleWorld::readRender).
    Result cpuParticleReadRender(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        RenderParticle* particles, std::size_t capacity, std::size_t& written,
        double* custom = nullptr, std::size_t customStride = 0) const noexcept;
    bool popCpuParticleEvent(CpuParticleEvent& out) noexcept;
    Result cpuParticleCount(const SpawnableScope& scope,
                            const std::uint8_t systemId[16],
                            std::size_t& out) const noexcept;
    Result cpuParticleAt(const SpawnableScope& scope,
                         const std::uint8_t systemId[16], std::size_t index,
                         CpuParticleSnapshot& out) const noexcept;
    bool popCpuParticleEvent(const SpawnableScope& scope,
                             CpuParticleEvent& out) noexcept;

private:
    friend class SpawnableHostPool;
    friend class EffectWorld;
    friend class topology::CpuRibbonPlayback;
    friend class topology::SpawnableCpuRibbonSource;
    bool reserveEffectWorldExecution() noexcept;
    void releaseEffectWorldExecution() noexcept;
    bool reserveCpuRibbonExecution() noexcept;
    void releaseCpuRibbonExecution() noexcept;
    void cpuRibbonSetPublicationBlocked(bool blocked) noexcept;
    Result advanceForEffectWorld(double at, double delta);
    Result advanceImpl(double at, double delta, bool cpuRibbon, bool effectWorld);
    Result cpuRibbonStop();
    // Graceful root end for private Ribbon playback: runs root On Destroy and
    // routes like requestNaturalEnd. Retirements with pending journals are
    // deferred to the next cpuRibbonAdvance barrier (no barrier here).
    Result cpuRibbonRequestNaturalEnd();
    Result cpuRibbonForceTerminate(const SpawnableScope& scope);
    Result cpuRibbonSetTimeScale(double ratio) noexcept;
    Result stopImpl();
    Result requestNaturalEndImpl();
    Result forceTerminateImpl(const SpawnableScope& scope);
    Result dispatchSignalImpl(const std::uint8_t nodeId[16]);
    Result notifyEndRequestImpl(const SpawnableScope& scope, const std::uint8_t nodeId[16]);
    Result setGamePropertyImpl(const char* name, const double* values, std::size_t width);
    Result setHostQualityImpl(const HostQualitySnapshot& snapshot);
    // Serialized cleanup boundary only. This reports completed destructive
    // host cleanup, not whether an earlier operation succeeded.
    Result cpuRibbonCleanupStopped(bool& stopped) const noexcept;
    // Experimental playback admission only; not a public capture API.
    Result cpuRibbonMaintenancePreflight() const noexcept;
    Result cpuRibbonAdvancePreflight() const noexcept;
    // Private experimental advance; unserviced retirement is fail-closed.
    using CpuRibbonBarrier = Result (*)(void*, const SpawnableDebugTarget&,
        const CpuParticleWorld&) noexcept;
    Result cpuRibbonAdvance(double at, double delta, CpuRibbonBarrier callback, void* context);
    Result cpuRibbonAuthorizeSource(const topology::SpawnableCpuRibbonSource* source,
        const SpawnableDebugTarget& target) noexcept;
    void cpuRibbonClearAuthorization() noexcept;
    Result cpuRibbonReclaimRetired(const SpawnableDebugTarget& target, bool& retired) noexcept;
    // Serialized experimental playback failure: invalidate capture and
    // latch the first host failure. Does not stop or recycle the host.
    Result cpuRibbonFailClosed(Result reason) noexcept;
    Result cpuRibbonClaim(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator& coordinator, const topology::SpawnableCpuRibbonSource* source) noexcept;
    Result cpuRibbonValidate(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t epoch,
        const topology::SpawnableCpuRibbonSource* source) noexcept;
    Result cpuRibbonInspect(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, CpuTopologyJournalInspection& inspection,
        const topology::SpawnableCpuRibbonSource* source) noexcept;
    Result cpuRibbonCapture(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
        std::size_t& eventCount, topology::Node* nodes, std::size_t nodeCapacity,
        std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token,
        const topology::SpawnableCpuRibbonSource* source) noexcept;
    Result cpuRibbonCommit(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token,
        const topology::SpawnableCpuRibbonSource* source) noexcept;
    Result cpuRibbonAbort(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token,
        const topology::SpawnableCpuRibbonSource* source) noexcept;
    // Coordinator-only reads belonging to an outstanding journal capture.
    Result cpuRibbonReadCapturedParticles(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token, CpuParticleSnapshot* particles, std::size_t capacity,
        std::size_t expectedCount, const topology::SpawnableCpuRibbonSource* source) noexcept;
    // Scope-local Ribbon clock: root age for the Effect scope, and the
    // instance's own age (root age minus its spawn time) for a template scope.
    Result cpuRibbonCapturedEffectTime(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token, double& effectTime,
        const topology::SpawnableCpuRibbonSource* source) noexcept;
    Result prepareForPoolReuse() noexcept;
    Result resetForPoolReuse() noexcept;
    struct Impl;
    explicit SpawnableHost(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

}
