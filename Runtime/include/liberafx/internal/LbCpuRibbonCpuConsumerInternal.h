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
    // Zero epoch/revision with a nonzero serial represents a terminal empty
    // frame after natural root finish; no stream or geometry is borrowed.
    std::uint64_t epoch = 0, geometryRevision = 0, copySerial = 0;
};
using CpuRibbonCpuSink = bool (*)(void*, const CpuRibbonCpuStamp&, RenderBatch) noexcept;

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
    Result configureTrail(std::size_t maxParticles, std::size_t maxPoints, double minDistance) noexcept;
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
    // Copies the selected root system's packet synchronously into a
    // caller-owned, already-reserved engine slot. The callback must not
    // retain Core's borrow or invoke engine submission.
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
    // Copies the unmodified owner particle snapshot for an Issued ticket, on
    // the owner thread, before recording or detached publication. The stamp is
    // exactly the one delivered to prepareFrame's sink. No Host or Core
    // pointer escapes and no journal is drained. A natural terminal empty
    // frame returns zero particles and the sink's zero-epoch stamp.
    // Optional time receives the same Host's clock, checked against the
    // captured Chain's effect time before any output is accepted.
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
    struct FrameSlot final {
        std::uint64_t ticket = 0;
        FrameState state = FrameState::Empty;
        std::thread::id thread{};
        bool detachedCopy = false;
        CpuRibbonCpuStamp stamp{};
    };
    enum class FrameAction { None, Stop, Force };
    auto closeForAction(FrameAction action, bool& completed) noexcept -> Result;
    void finishFrameAction(FrameAction action, Result result) noexcept;
    void releaseRetentionIfIdle() noexcept;
    static auto copyPacket(void* context, const CpuRibbonPacket& packet) noexcept -> Result;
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
    SpawnableHostEvent pendingHostEvent_{};
    NamedIoEvent pendingGameIoEvent_{};
    std::uint64_t eventSerial_ = 0, hostEventSerial_ = 0, gameIoEventSerial_ = 0;
    bool inputMode_ = false, legacyAdvanced_ = false, rootOnly_ = false;
    bool trailEnabled_ = false;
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
