#pragma once

#include "liberafx/LbCpuRibbonOwner.h"
#include "liberafx/host/LbPreparedPlayback.h"
#include <array>
#include <memory>

namespace liberafx::topology {

// Private experimental Core playback building block, not a supported API. Calls
// must use the creation thread; destruction also remains its responsibility.
// The caller exclusively serializes ALL host/pool/debug operations and joins
// workers before every call and destruction. The supplied host or pool must
// not be used independently during this object's lifetime.
using CpuRibbonHostOperation = Result (*)(void*, SpawnableHost&);
using CpuRibbonSharedFrameVisitor = Result (*)(void*, const SpawnableHost&,
    const CpuTopologyChainFrame&) noexcept;

// Synchronously borrowed input snapshot. Names must be NUL-terminated and
// values remain caller-owned until advanceWithInputs returns. Input order is
// preserved; repeated names are not coalesced. Optional quality is applied
// after properties at the same admitted boundary. Signals are not supported.
inline constexpr auto cpuRibbonPlaybackMaxTrailSystems = std::size_t{8};
struct CpuRibbonGameProperty final {
    std::array<char, 128> name{};
    std::array<double, 16> values{};
    std::size_t width = 0;
};
struct CpuRibbonFrameInputs final {
    const CpuRibbonGameProperty* properties = nullptr;
    std::size_t propertyCount = 0;
    bool hasTimeScale = false;
    double timeScale = 1;
    bool hasQuality = false;
    HostQualitySnapshot quality{};
};

struct CpuRibbonPlaybackDiagnostic final {
    std::size_t streamCapacity = 0, requiredStreams = 0;
    bool streamCapacityKnown = false, hasStream = false, terminal = false;
    bool shutdownAttempted = false;
    Result firstFailure = Result::Ok, lastFailure = Result::Ok;
    Result firstShutdownFailure = Result::Ok, lastShutdownResult = Result::Ok;
    SpawnableCpuTopologyStream stream{};
    CpuRibbonCapacityDiagnostic owner{};
};

class LIBRA_RUNTIME_CORE_API CpuRibbonPlayback final {
public:
    static Result createForHost(std::shared_ptr<SpawnableHost> host, std::uint32_t relation,
        CpuRibbonLimits limits, std::size_t streamCapacity, std::unique_ptr<CpuRibbonPlayback>& out) noexcept;
    static Result createForPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
        std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
        std::unique_ptr<CpuRibbonPlayback>& out) noexcept;
    // Transfers the actual prepared host/lease only on success. The caller
    // must stop using all previous borrows. Pool lookup and later destruction
    // remain on the pool owner thread.
    static Result createForPreparedHost(host::PlaybackHost& prepared, std::uint32_t relation,
        CpuRibbonLimits limits, std::size_t streamCapacity,
        std::unique_ptr<CpuRibbonPlayback>& out) noexcept;
    ~CpuRibbonPlayback();
    CpuRibbonPlayback(const CpuRibbonPlayback&) = delete;
    CpuRibbonPlayback& operator=(const CpuRibbonPlayback&) = delete;
    // Must run before the first reconciliation/advance. All owner scratch is
    // allocated here, not in a scheduler barrier.
    Result configureTopology(const CpuTopologyConfig& config) noexcept;
    Result configureSystemTopology(const std::uint8_t systemId[16], const CpuTopologyConfig& config,
        std::size_t ownerCount) noexcept;
    Result configureTrail(std::size_t maxParticles, std::size_t maxPoints, double minDistance) noexcept;
    // Multi-system alternative to configureTrail: a dedicated bank of
    // ownerCount (1..streamCapacity) Trail owners for one system, allocated
    // here. Streams of that system bind only from it (InsufficientWork when
    // exhausted); other systems keep plain owners. Never mixed with
    // configureTrail; growStreams is then unsupported.
    Result configureSystemTrail(const std::uint8_t systemId[16], std::size_t maxParticles,
        std::size_t maxPoints, double minDistance, std::size_t ownerCount) noexcept;
    Result configureSpatial(double radius, std::size_t maxNeighbors, std::size_t budget) noexcept;
    Result configureSystemSpatial(const std::uint8_t systemId[16], double radius,
        std::size_t maxNeighbors, std::size_t budget, std::size_t ownerCount) noexcept;
    Result applyTopologyMaterial(const SpawnableScope& scope, const std::uint8_t systemId[16],
        const CpuParticleSnapshot* particles, LibraParticleMaterialValues* values,
        std::size_t count, const std::uint32_t* customSlots, std::size_t slotCount) const noexcept;

    // Enumerates all live streams, reconciles holders and maintains each
    // journal. No Draw is necessary. A non-Ok result gates all Draws.
    Result synchronize() noexcept;
    // Legacy callbacks are rejected without invoking them. Arbitrary host
    // operations cannot be suspended safely. This is not a public engine API.
    Result transact(CpuRibbonHostOperation operation, void* context) noexcept;
    // Explicit operations reconcile before and after the host operation. A
    // retryable post-operation maintenance failure requires synchronize;
    // repeating a completed operation is never a maintenance retry.
    Result stop() noexcept;
    Result forceTerminate(const SpawnableScope& scope) noexcept;
    Result stopForPrivateFrame() noexcept;
    Result forceForPrivateFrame(const SpawnableScope& scope) noexcept;
    // Graceful root end (root On Destroy, routes). Same reconcile/failure
    // rules as stopForPrivateFrame; playback continues until the Host is
    // quiescent and journal retirements drain in later advances.
    Result requestNaturalEndForPrivateFrame() noexcept;
    // A failed advance is terminal, including queue backpressure. A private
    // owner-thread barrier services retirement journals synchronously; it
    // never suspends or retries a partially completed scheduler operation.
    Result advance(double at, double delta) noexcept;
    // The adapter must reserve its physical consumer slot and submission
    // ticket before this call, and retain the whole snapshot on backpressure.
    // After any input is applied, failure is terminal: never retry a partial
    // sequence or advance. This supports root Game IO properties only.
    Result advanceWithInputs(double at, double delta, const CpuRibbonFrameInputs& inputs) noexcept;
    // NotReady until reconciliation succeeds; no event is consumed on error.
    // Cleanup events become readable after a successful explicit shutdown,
    // but never after a terminal or abandoned-reconciliation failure.
    Result popEvent(SpawnableHostEvent& out, bool& available) noexcept;
    Result popGameIoEvent(NamedIoEvent& out, bool& available) noexcept;
    Result timeSnapshot(EffectTimeSnapshot& time, bool& rootFinished) noexcept;
    // Value copies of the owned Host, owner thread only and never while an
    // operation is active. No Host pointer is lent to the caller.
    Result rootValue(const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept;
    Result childValue(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
        const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept;
    Result scopeEmissionEnd(const SpawnableScope& scope, double& endTime) noexcept;
    // Teardown only, including after a terminal operation failure. A completed
    // host stop or root force is identified explicitly, never from NotReady.
    // Does not recover playback. Join workers first; on failure keep holders
    // until serialized destruction and report the failure.
    Result shutdown() noexcept;
    // Copies the last successfully synchronized live identities. Output,
    // written and required must not overlap. On insufficient capacity output
    // remains unchanged and required is the full count. Do not retain
    // identities across host operations without looking them up again.
    Result copyStreams(SpawnableCpuTopologyStream* output, std::size_t capacity,
        std::size_t& written, std::size_t& required) noexcept;
    Result growStreams(std::size_t capacity) noexcept;
    Result growOwner(const SpawnableCpuTopologyStream& stream, CpuRibbonLimits limits) noexcept;
    Result ownerDiagnostic(const SpawnableCpuTopologyStream& stream,
        CpuRibbonCapacityDiagnostic& out) noexcept;
    Result update(const SpawnableCpuTopologyStream& stream, double widthScale,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept;
    Result update(const SpawnableCpuTopologyStream& stream, double widthScale,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling) noexcept;
    Result update(const SpawnableCpuTopologyStream& stream, double widthScale,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave) noexcept;
    Result retryGeometry(const SpawnableCpuTopologyStream& stream) noexcept;
    Result visit(const SpawnableCpuTopologyStream& stream, CpuRibbonVisitor visitor, void* context) noexcept;
    // Same synchronized scope/system owner as visit(); does not build Ribbon
    // geometry or permit a second journal drain. Borrow ends with callback.
    Result visitChain(const SpawnableCpuTopologyStream& stream,
        CpuTopologyChainVisitor visitor, void* context) noexcept;
    // One same-epoch synchronous read of the reserved Host and its existing
    // scope/system Chain. The callback may use const host reads to copy e.g.
    // Sprite timing/material data but may not retain references, submit engine
    // work, cast away const, mutate the host, or reenter playback. All host and
    // pool use remains exclusively serialized by this playback owner.
    Result visitSharedFrame(const SpawnableCpuTopologyStream& stream,
        CpuRibbonSharedFrameVisitor visitor, void* context) noexcept;
    CpuRibbonPlaybackDiagnostic diagnostic() const noexcept;
    // Test seam: fail a barrier immediately after the specified successful
    // owner commit. No callback is invoked; unavailable during playback work.
    Result failBarrierAfterCommitsForTesting(std::size_t commits, Result failure) noexcept;
private:
    enum class HostAction { Stop, ForceTerminate, NaturalEnd };
    struct Impl;
    explicit CpuRibbonPlayback(std::unique_ptr<Impl> impl) noexcept;
    // Owner thread, idle, ready and non-terminal; resolves the owned Host.
    Result readableHost(SpawnableHost*& host) noexcept;
    static Result maintenancePreflight(const SpawnableHost& host) noexcept;
    static Result advancePreflight(const SpawnableHost& host) noexcept;
    static Result quarantine(SpawnableHost& host, Result reason) noexcept;
    static Result maintenanceBarrier(void* context, const SpawnableDebugTarget& target,
        const CpuParticleWorld& world) noexcept;
    Result runHostAction(HostAction action, const SpawnableScope* scope,
        bool terminalOnPostFailure) noexcept;
    Result advanceFrameInternal(double at, double delta, const CpuRibbonFrameInputs& inputs,
        bool terminalOnPostFailure) noexcept;
    static Result create(std::shared_ptr<SpawnableHost> host, std::shared_ptr<SpawnableHostPool> pool,
        SpawnableHostLease lease, std::uint32_t relation, CpuRibbonLimits limits,
        std::size_t streamCapacity, std::unique_ptr<CpuRibbonPlayback>& out) noexcept;
    std::unique_ptr<Impl> impl_;
};
}
