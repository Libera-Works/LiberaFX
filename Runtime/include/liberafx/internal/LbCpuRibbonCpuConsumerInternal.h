#pragma once

#include "LbCpuRibbonPlaybackInternal.h"
#include "liberafx/LbCpuRibbonQueue.h"
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace liberafx::topology {

struct CpuRibbonCpuStamp final {
    SpawnableCpuTopologyStream stream{};
    // Zero epoch/revision with a nonzero serial represents an empty frame with
    // no borrowed stream or geometry: after natural root finish, or (child
    // scope mode) when no scope of the selected system is currently listed.
    // In child scope mode a nonempty frame aggregates every listed scope of
    // the system; stream/epoch/revision then identify only its first scope in
    // (kind, containerId, instanceId) order and are not a per-scope lease.
    std::uint64_t epoch = 0, geometryRevision = 0, copySerial = 0;
};
using CpuRibbonCpuSink = bool (*)(void*, const CpuRibbonCpuStamp&, RenderBatch) noexcept;

// Child scope mode: one recorded (stream, epoch) per scope appended to an
// issued frame, in draw order. The shared particle copy reads exactly these
// scopes, so a Sprite never draws an instance the Ribbon frame did not.
inline constexpr auto cpuRibbonCpuMaxFrameScopes = std::size_t{128};
struct CpuRibbonCpuScopeLease final {
    SpawnableCpuTopologyStream stream{};
    std::uint64_t epoch = 0;
};

// Multi-system frame: one Host advance, then every listed CPU system of the
// SAME effect is prepared from its own scope/system owners into its own sink,
// in list order. Systems never share geometry, Trail history, wave clock,
// material or particle copies. systemId values must be distinct; profile and
// wave pointers are borrowed for the call only (wave requires profile).
// Failure of any system fails the whole frame: the caller must discard every
// copy already accepted by earlier sinks of the same ticket and publish none.
inline constexpr auto cpuRibbonCpuMaxFrameSystems = std::size_t{8};
struct CpuRibbonCpuSystemFrame final {
    const std::uint8_t* systemId = nullptr;
    double width = 1;
    LibraFlexiblePlaneOptions options{};
    RibbonMode mode{};
    const RibbonProfile* profile = nullptr;
    RibbonProfileSampling sampling{};
    const RibbonWidthWave* wave = nullptr;
    DrawCommand draw{};
    CpuRibbonCpuSink copy = nullptr;
    void* context = nullptr;
};

// Private CPU-only slice, not a supported engine API. It creates its own Host and never lends it to the
// caller. The callback must synchronously consume/copy the complete batch;
// the stamped lease ends on callback return. Acceptance is only a CPU-copy
// acknowledgement, not GPU completion.
// No engine adapter may expose this as a rendered feature.
class LIBRA_RUNTIME_CORE_API CpuRibbonCpuConsumer final
    : public std::enable_shared_from_this<CpuRibbonCpuConsumer> {
public:
    static Result create(SpawnablePackage package, const SpawnableHostOptions& options,
        std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
        std::size_t vertexCapacity, std::size_t indexCapacity,
        std::shared_ptr<CpuRibbonCpuConsumer>& out) noexcept;
    // Sets the host basis before exclusive reservation and before any
    // advance. Geometry remains in effect space; the adapter owns its draw
    // transform and spatial input conversion.
    static Result createWithCoordinateBasis(SpawnablePackage package, const SpawnableHostOptions& options,
        const CoordinateBasis& basis, std::uint32_t relation, CpuRibbonLimits limits,
        std::size_t streamCapacity, std::size_t vertexCapacity, std::size_t indexCapacity,
        std::shared_ptr<CpuRibbonCpuConsumer>& out) noexcept;
    CpuRibbonCpuConsumer(const CpuRibbonCpuConsumer&) = delete;
    CpuRibbonCpuConsumer& operator=(const CpuRibbonCpuConsumer&) = delete;

    // Explicit, root-only and before any frame or playback operation.
    Result configureTopology(const CpuTopologyConfig& config) noexcept;
    Result configureSystemTopology(const std::uint8_t systemId[16], const CpuTopologyConfig& config,
        std::size_t ownerCount) noexcept;
    Result configureTrail(std::size_t maxParticles, std::size_t maxPoints, double minDistance) noexcept;
    // Multi-system form: Trail for one system only, with ownerCount owners
    // reserved for its (root or instance) scopes. Repeat per Trail system
    // before any frame; never combined with configureTrail.
    Result configureSystemTrail(const std::uint8_t systemId[16], std::size_t maxParticles,
        std::size_t maxPoints, double minDistance, std::size_t ownerCount) noexcept;
    Result configureSpatial(double radius, std::size_t maxNeighbors, std::size_t budget) noexcept;
    Result configureSystemSpatial(const std::uint8_t systemId[16], double radius,
        std::size_t maxNeighbors, std::size_t budget, std::size_t ownerCount) noexcept;
    Result applyTopologyMaterial(const SpawnableScope& scope, const std::uint8_t systemId[16],
        const CpuParticleSnapshot* particles, LibraParticleMaterialValues* values,
        std::size_t count, const std::uint32_t* customSlots, std::size_t slotCount) const noexcept;
    Result advance(double at, double delta) noexcept;
    // The engine reserves its physical slot first. ReserveFrame then reserves
    // the matching Core slot; no input or clock is changed on backpressure.
    // Begin/recorded run on the recording thread. Abandon and complete run
    // on the owner thread only after the adapter proves no remaining GPU use.
    Result reserveFrame(std::size_t slot, std::uint64_t& ticket) noexcept;
    // Alternative for an adapter which will publish a deep, independent
    // engine-owned snapshot. This does not reserve or retire GPU resources.
    Result reserveDetachedCopy(std::size_t slot, std::uint64_t& ticket) noexcept;
    Result advanceReserved(std::uint64_t ticket, double at, double delta,
        const CpuRibbonFrameInputs& inputs) noexcept;
    // Frame mode only, instead of advanceReserved: a boundary frame that does
    // not advance effect time. Force-terminates one existing child instance
    // and its descendants (siblings and root remain) and reconciles owners,
    // so the frame prepared from this ticket omits their streams. A missing
    // target returns InvalidHandle without touching the Host (abandon the
    // ticket); any later failure is terminal for the frame path.
    Result forceScopeReserved(std::uint64_t ticket, const SpawnableScope& scope) noexcept;
    // Copies the selected root system's packet synchronously into a
    // caller-owned, already-reserved engine slot. The callback must not
    // retain Core's borrow or invoke engine submission.
    // Child scope mode (package with Spawnable templates, including nested
    // templates, destroy/signal routes and Delay, but no Game I/O): every listed root/instance
    // scope of systemId is updated by its own owner, then appended to ONE
    // command in deterministic scope order with rebased indices. Chains never
    // cross scopes. Geometry stays effect space, so one adapter transform
    // applies to all instances. Each pooled owner keeps its own Trail history
    // (cleared on bind/release) and samples wave with its scope-local clock
    // (instance age). copyPreparedParticles concatenates the unmodified
    // particles of exactly the scopes appended to that frame, in the same order.
    Result prepareFrame(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode, const DrawCommand& draw,
        CpuRibbonCpuSink copy, void* context) noexcept;
    Result prepareFrame(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode, RibbonProfile profile,
        RibbonProfileSampling sampling, const DrawCommand& draw,
        CpuRibbonCpuSink copy, void* context) noexcept;
    Result prepareFrame(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode, RibbonProfile profile,
        RibbonProfileSampling sampling, RibbonWidthWave wave, const DrawCommand& draw,
        CpuRibbonCpuSink copy, void* context) noexcept;
    // Prepares 1..cpuRibbonCpuMaxFrameSystems systems for one Advanced ticket.
    // The single-system overloads are this call with one entry (index 0).
    Result prepareFrameSystems(std::uint64_t ticket, const CpuRibbonCpuSystemFrame* systems,
        std::size_t count) noexcept;
    // Copies the unmodified owner particle snapshot for an Issued ticket, on
    // the owner thread, before recording or detached publication. The stamp is
    // exactly the one delivered to prepareFrame's sink. No Host or Core
    // pointer escapes and no journal is drained. A natural terminal empty
    // frame returns zero particles and the sink's zero-epoch stamp.
    // Optional time receives the same Host's clock, checked against the
    // captured Chain's effect time before any output is accepted.
    // Child scope mode: every scope recorded for the ticket must still hold
    // its recorded epoch (otherwise InvalidHandle, nothing accepted); the
    // particles of all scopes are concatenated in the frame's scope order.
    // Their effect times are scope-local (instance age), so only finiteness
    // and the root Host clock are checked; an empty child frame (no live
    // scope) is valid while the root is still running.
    // Output, written, required, stamp and time must not overlap; invalid ranges
    // are rejected before changing any output. On insufficient
    // capacity, output and stamp are unchanged, written is zero and required
    // is the full count; this can be retried while the ticket remains Issued.
    // On other errors after range validation written and required are zero,
    // stamp and optional time are unchanged, and output must be discarded.
    // The caller owns retirement of a successful copy on later lifecycle or
    // frame failures.
    // Releasing a detached ticket does not itself publish engine work.
    Result copyPreparedParticles(std::uint64_t ticket, CpuParticleSnapshot* output,
        std::size_t capacity, std::size_t& written, std::size_t& required,
        CpuRibbonCpuStamp& stamp, EffectTimeSnapshot* time = nullptr) noexcept;
    // Same contract for the system at systemIndex of prepareFrameSystems. An
    // index outside the prepared list returns InvalidArgument without failing
    // the frame. Index 0 is equivalent to copyPreparedParticles.
    Result copyPreparedSystemParticles(std::uint64_t ticket, std::size_t systemIndex,
        CpuParticleSnapshot* output, std::size_t capacity, std::size_t& written,
        std::size_t& required, CpuRibbonCpuStamp& stamp, EffectTimeSnapshot* time = nullptr) noexcept;
    Result beginFrame(std::uint64_t ticket) noexcept;
    Result recordedFrame(std::uint64_t ticket) noexcept;
    Result abandonFrame(std::uint64_t ticket) noexcept;
    Result completeFrame(std::uint64_t ticket) noexcept;
    // Only for reserveDetachedCopy tickets, after the engine has accepted a
    // complete immutable copy with no reference to this consumer, its Host,
    // packet or reusable storage. Engine resources and future scene admission
    // remain the adapter/engine's responsibility. Not a GPU completion.
    Result publishDetachedCopy(std::uint64_t ticket) noexcept;
    // Tokens are scoped to this exact consumer. Engine callbacks and GPU
    // cohorts must retain it until their own actual completion boundary.
    Result closeFrameAdmission() noexcept;
    // Separate per-channel FIFO leases; no cross-channel ordering is implied.
    // A successful peek is stable until the matching acknowledgement. Output
    // is withheld while any advanced frame has not finished recording.
    Result peekHostEvent(SpawnableHostEvent& event, std::uint64_t& serial, bool& available) noexcept;
    Result acknowledgeHostEvent(std::uint64_t serial) noexcept;
    Result peekGameIoEvent(NamedIoEvent& event, std::uint64_t& serial, bool& available) noexcept;
    Result acknowledgeGameIoEvent(std::uint64_t serial) noexcept;
    Result gameIoPortName(std::size_t index, std::array<char, 128>& name) noexcept;
    Result timeSnapshot(EffectTimeSnapshot& time, bool& rootFinished) noexcept;
    // Read-only value copies from this consumer's own Host for a co-owned GPU
    // path of the same effect (mixed CPU+GPU, experimental). Owner thread,
    // non-reentrant, and only between frames (no advanced frame awaiting
    // publication), so values are those of the last published Host state.
    // The Host is never lent; events are not consumed.
    Result rootValue(const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept;
    Result childValue(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
        const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) noexcept;
    Result scopeEmissionEnd(const SpawnableScope& scope, double& endTime) noexcept;
    Result copyStreams(SpawnableCpuTopologyStream* output, std::size_t capacity,
        std::size_t& written, std::size_t& required) noexcept;
    Result update(const SpawnableCpuTopologyStream& stream, double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode) noexcept;
    Result update(const SpawnableCpuTopologyStream& stream, double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling) noexcept;
    Result update(const SpawnableCpuTopologyStream& stream, double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode,
        RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave) noexcept;
    CpuRibbonQueueResult consume(const SpawnableCpuTopologyStream& stream,
        const DrawCommand& draw, CpuRibbonCpuSink callback, void* context) noexcept;
    Result forceTerminate(const SpawnableScope& scope) noexcept;
    Result stop() noexcept;
    // Frame mode only: graceful root end between frames (no reserved slot in
    // flight). Root On Destroy and destroy routes run in the Host; admission
    // stays open so the remaining instances keep drawing until they retire.
    // Failure is terminal for the frame path, like an advance failure.
    Result requestNaturalEnd() noexcept;
    Result shutdown() noexcept;
    // Destructive owner-thread teardown for this private, exclusively owned
    // detached-copy path only. Admission is closed, all pending outputs are
    // discarded, and the Host is destroyed even if shutdown reports failure.
    // The caller must first stop scene admission and ensure all synchronous
    // callbacks have returned and no engine object borrows Core storage.
    // Any outstanding GPU ticket rejects the operation without reclamation.
    // On Ok, shutdownResult reports the attempted Host shutdown separately;
    // no later operation or event delivery is possible.
    Result discardDetachedForTeardown(Result& shutdownResult) noexcept;
    // Stops the old private Host first, then creates a fresh standalone Host.
    // Failure leaves the old Host shut down, never revives old stream IDs.
    Result reset(SpawnablePackage package, const SpawnableHostOptions& options) noexcept;
private:
    CpuRibbonCpuConsumer(std::unique_ptr<CpuRibbonPlayback> playback,
        std::uint32_t relation, CpuRibbonLimits limits, std::size_t streamCapacity,
        std::size_t vertexCapacity, std::size_t indexCapacity);
    struct Guard final {
        bool& active;
        explicit Guard(bool& value) noexcept : active(value) { active = true; }
        ~Guard() { active = false; }
    };
    auto available() const noexcept -> bool;
    auto outputPending() const noexcept -> bool;
    auto eventPublicationStatus() noexcept -> Result;
    auto reserveFrameImpl(std::size_t slot, std::uint64_t& ticket, bool detachedCopy) noexcept -> Result;
    auto advanceWithInputs(double at, double delta, const CpuRibbonFrameInputs& inputs) noexcept -> Result;
    auto prepareFrameImpl(std::uint64_t ticket, const std::uint8_t systemId[16], double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode, const RibbonProfile* profile,
        RibbonProfileSampling sampling, const RibbonWidthWave* wave, const DrawCommand& draw,
        CpuRibbonCpuSink copy, void* context) noexcept -> Result;
    enum class FrameState { Empty, Reserved, Advanced, Issued, Recording, Submitted };
    struct SystemRecord final {
        CpuRibbonCpuStamp stamp{};
        std::size_t scopeCount = 0;
        std::array<CpuRibbonCpuScopeLease, cpuRibbonCpuMaxFrameScopes> scopes{};
    };
    struct FrameSlot final {
        std::uint64_t ticket = 0;
        FrameState state = FrameState::Empty;
        std::thread::id thread{};
        bool detachedCopy = false;
        // Only [0, systemCount) is meaningful; stale records are never read.
        std::size_t systemCount = 0;
        std::array<SystemRecord, cpuRibbonCpuMaxFrameSystems> systems{};
    };
    // Resets in place; the slot is too large for a temporary.
    static void resetSlot(FrameSlot& slot) noexcept;
    auto prepareSystem(const CpuRibbonCpuSystemFrame& frame, const SpawnableCpuTopologyStream* streams,
        std::size_t count, SystemRecord& record) noexcept -> Result;
    enum class FrameAction { None, Stop, Force };
    auto closeForAction(FrameAction action, bool& completed) noexcept -> Result;
    void finishFrameAction(FrameAction action, Result result) noexcept;
    void releaseRetentionIfIdle() noexcept;
    static auto copyPacket(void* context, const CpuRibbonPacket& packet) noexcept -> Result;
    static auto appendPacket(void* context, const CpuRibbonPacket& packet) noexcept -> Result;
    auto framePathAllowed() const noexcept -> bool { return rootOnly_ || childScopes_; }
    auto submitCopied(const CpuRibbonCpuStamp& stamp, const DrawCommand& draw,
        CpuRibbonCpuSink callback, void* context) noexcept -> RenderResult;
    auto prepareChildScopes(const std::uint8_t systemId[16], double width,
        const LibraFlexiblePlaneOptions& options, RibbonMode mode, const RibbonProfile* profile,
        RibbonProfileSampling sampling, const RibbonWidthWave* wave,
        const SpawnableCpuTopologyStream* streams, std::size_t count,
        const DrawCommand& draw, CpuRibbonCpuSink copy, void* context, CpuRibbonCpuStamp& stamp) noexcept -> Result;
    std::thread::id thread_;
    bool active_ = false;
    CoordinateBasis basis_{};
    std::uint32_t relation_ = 0;
    CpuRibbonLimits limits_{};
    std::size_t streamCapacity_ = 0;
    std::unique_ptr<CpuRibbonPlayback> playback_;
    std::vector<RenderVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    std::vector<std::array<char, 128>> portNames_;
    std::size_t vertexCount_ = 0, indexCount_ = 0;
    std::uint64_t packetEpoch_ = 0, packetRevision_ = 0, copySerial_ = 0;
    // Scratch filled by prepareChildScopes; moved into the Issued frame slot.
    std::size_t preparedScopeCount_ = 0;
    std::array<CpuRibbonCpuScopeLease, cpuRibbonCpuMaxFrameScopes> preparedScopes_{};
    // Per-system records of the frame being prepared; moved into the slot
    // only after every system succeeded.
    std::array<SystemRecord, cpuRibbonCpuMaxFrameSystems> preparedSystems_{};
    SpawnableHostEvent pendingHostEvent_{};
    NamedIoEvent pendingGameIoEvent_{};
    std::uint64_t eventSerial_ = 0, hostEventSerial_ = 0, gameIoEventSerial_ = 0;
    bool inputMode_ = false, legacyAdvanced_ = false, rootOnly_ = false, childScopes_ = false;
    bool trailEnabled_ = false, systemTrails_ = false;
    bool hostEventsDrained_ = true, gameIoEventsDrained_ = true;
    std::mutex frameMutex_;
    std::array<FrameSlot, 2> frameSlots_{};
    std::shared_ptr<CpuRibbonCpuConsumer> frameRetention_;
    std::uint64_t frameSerial_ = 0;
    bool frameMode_ = false, preparingFrame_ = false;
    bool frameAdmission_ = true, frameBusy_ = false, frameFailed_ = false;
    FrameAction pendingAction_ = FrameAction::None, completedAction_ = FrameAction::None;
};
}
