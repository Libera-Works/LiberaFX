// GPU particle runtime (private): per-program render-thread state (FLiberaGpuState), particle
// resources and consumer leases. Shared by the runtime, its verification and the automation tests.
#pragma once
#include "LiberaGpuAsyncReadback.h"
#include "LiberaGpuFluid3D.h"
#include "LiberaGpuSceneDepth.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuPool.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

inline uint32 ComponentPacketWord(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 |
        uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}

struct FLiberaGpuFrame
{
    uint32 SpawnStart = 0;
    uint32 SpawnCount = 0;
    uint32 Seed = 0;
    uint32 Frame = 0;
    // #213: particles born before this frame (mod 2^32); the shader makes each newborn's id and Seed from it.
    uint32 SpawnTotal = 0;
    float Delta = 0;
    float Time = 0;
    // #109: the gpu-particle QualityTier constant, tier + 1 (0 = not provided, the shader reads High).
    uint32 QualityTier = 0;
    FVector2f Finish = FVector2f::ZeroVector; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> EventSpawnDrops; // #399 where dropped children are counted; may be null
    bool EventSpawnEnded = false; // #290 after Finish the root takes no GPU events any more
    FVector3f Position = FVector3f::ZeroVector;
    FMatrix44f EmitterTransform = FMatrix44f::Identity;
    // #128 the gpu-particle Owner Discontinuity rows (FieldMappings rows 16-21): 0 (Happened, Kind, Distance, 0), 1 (Offset, 0), 2-5 the Delta Matrix rows.
    FLiberaGpuEffectValues EffectValues;
    // #182 the Emitter Delta Matrix rows and (Delta Position, 0) of this step (FieldMappings rows 22-26).
    FVector4f EmitterDelta[FLiberaGpuEffectValues::EmitterDeltaRowCount] = {FVector4f(1, 0, 0, 0), FVector4f(0, 1, 0, 0),
        FVector4f(0, 0, 1, 0), FVector4f(0, 0, 0, 1), FVector4f(0, 0, 0, 0)};
    TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> WorldFields;
    // #140: the GPU Point Set sources of the scope, installed into WorldFields before the step.
    TArray<TSharedPtr<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>> PointSets;
};

inline bool IsFiniteAffineDrawTransform(const FMatrix44f& matrix)
{
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
            if (!FMath::IsFinite(matrix.M[row][column])) return false;
    return FMath::Abs(matrix.M[3][0]) <= 1e-5f && FMath::Abs(matrix.M[3][1]) <= 1e-5f &&
        FMath::Abs(matrix.M[3][2]) <= 1e-5f && FMath::Abs(matrix.M[3][3] - 1) <= 1e-5f;
}

inline FMatrix44f RelativeToEmitter(const FMatrix44f& authored, const FVector3f& emitterPosition)
{
    auto result = authored;
    for (auto row = 0; row < 3; ++row)
        result.M[row][3] -= result.M[row][0] * emitterPosition.X +
            result.M[row][1] * emitterPosition.Y + result.M[row][2] * emitterPosition.Z;
    return result;
}

inline bool TransformGpuBounds(const FBox& source, const FMatrix44f& matrix, FBox& result)
{
    if (!source.IsValid || !IsFiniteAffineDrawTransform(matrix)) return false;
    result = FBox(ForceInit);
    for (auto corner = 0; corner < 8; ++corner)
    {
        auto point = FVector3f(
            (corner & 1) == 0 ? source.Min.X : source.Max.X,
            (corner & 2) == 0 ? source.Min.Y : source.Max.Y,
            (corner & 4) == 0 ? source.Min.Z : source.Max.Z);
        auto transformed = FVector3f(
            matrix.M[0][0] * point.X + matrix.M[0][1] * point.Y + matrix.M[0][2] * point.Z + matrix.M[0][3],
            matrix.M[1][0] * point.X + matrix.M[1][1] * point.Y + matrix.M[1][2] * point.Z + matrix.M[1][3],
            matrix.M[2][0] * point.X + matrix.M[2][1] * point.Y + matrix.M[2][2] * point.Z + matrix.M[2][3]);
        if (!FMath::IsFinite(transformed.X) || !FMath::IsFinite(transformed.Y) ||
            !FMath::IsFinite(transformed.Z)) return false;
        result += FVector(transformed);
    }
    return result.IsValid != 0;
}

struct FLiberaGpuRenderTexture
{
    bool bBuiltinWhite = false;
    FTextureReferenceRHIRef Reference;
    // Consumers retain their producer through queued rendering work. Producers
    // never retain consumers, so this cannot form a scope ownership cycle.
    TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe> GeneratedOwner;
    bool bGenerated = false;
    bool bGeneratedFields = false;
    bool bGeneratedStraight = false;
    // W7c: the state's captured scene depth (FLiberaGpuState::SceneDepth), bound at dispatch.
    bool bSceneDepth = false;

    FRHITexture* GetTexture() const;
};

struct FLiberaGpuFluid2DConfiguration
{
    liberafx::gpu::Fluid2DSettings Settings;
    float SizeScale = 100;
    FMatrix44f LocalToWorld = FMatrix44f::Identity;
    bool bVisible = true;
    bool bAutomaticPlane = true;
    FMatrix44f EffectToHost = FMatrix44f::Identity;
    FLiberaGpuFluidField FluidField;
    TStrongObjectPtr<UTexture2D> Texture; // of a Flow Map
};

template<typename Shader>
inline void AddLiberaFluidComputePass(FRDGBuilder& graph,
    const TShaderMapRef<Shader>& shader, const liberafx::gpu::Fluid2DDispatch& dispatch,
    const liberafx::gpu::Fluid2DUniforms& uniforms,
    const TArray<FRDGBufferRef>& fields, FRDGTextureRef output,
    uint32 width, uint32 height, const TCHAR* eventName, FRDGBufferRef worldFields = nullptr, FRHITexture* sourceMap = nullptr)
{
    auto parameters = graph.AllocParameters<typename Shader::FParameters>();
    parameters->LiberaFluidSourceMap = sourceMap; // FlowMap only
    parameters->LiberaFluidSourceMapSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
    // Every kernel declares the module's World Field buffer.
    if (!worldFields)
    {
        static const uint32 none = 0;
        worldFields = CreateStructuredBuffer(graph, TEXT("LiberaFluid.NoWorldFields"), 4, 1, &none, 4);
    }
    parameters->LiberaFluidWorldFieldData = graph.CreateSRV(worldFields);
    parameters->LiberaFluidWorldFieldWordCount = uniforms.worldFieldWordCount;
    for (auto index = 0; index < 5; ++index)
    {
        const auto& value = uniforms.placement[index];
        parameters->LiberaFluidPlacement[index] = FVector4f(value[0], value[1], value[2], value[3]);
    }
    if (dispatch.read0 != liberafx::gpu::Fluid2DField::None)
        parameters->LiberaFluidRead0 = graph.CreateSRV(fields[static_cast<int32>(dispatch.read0)]);
    if (dispatch.read1 != liberafx::gpu::Fluid2DField::None)
        parameters->LiberaFluidRead1 = graph.CreateSRV(fields[static_cast<int32>(dispatch.read1)]);
    if (dispatch.write0 != liberafx::gpu::Fluid2DField::None)
        parameters->LiberaFluidWrite0 = graph.CreateUAV(fields[static_cast<int32>(dispatch.write0)]);
    if (dispatch.write1 != liberafx::gpu::Fluid2DField::None)
        parameters->LiberaFluidWrite1 = graph.CreateUAV(fields[static_cast<int32>(dispatch.write1)]);
    if (dispatch.pass == liberafx::gpu::Fluid2DPass::RenderDye ||
        dispatch.pass == liberafx::gpu::Fluid2DPass::RenderFields ||
        dispatch.pass == liberafx::gpu::Fluid2DPass::RenderColor)
    {
        parameters->LiberaFluidOutput = graph.CreateUAV(output);
    }
    parameters->LiberaFluidGrid = FVector4f(uniforms.grid[0], uniforms.grid[1], uniforms.grid[2], uniforms.grid[3]);
    parameters->LiberaFluidDomain = FVector4f(uniforms.domain[0], uniforms.domain[1], uniforms.domain[2], uniforms.domain[3]);
    parameters->LiberaFluidSource = FVector4f(uniforms.source[0], uniforms.source[1], uniforms.source[2], uniforms.source[3]);
    parameters->LiberaFluidForce = FVector4f(uniforms.force[0], uniforms.force[1], uniforms.force[2], uniforms.force[3]);
    parameters->LiberaFluidColor = FVector4f(uniforms.color[0], uniforms.color[1], uniforms.color[2], uniforms.color[3]);
    parameters->LiberaFluidModel = FVector4f(uniforms.model[0], uniforms.model[1], uniforms.model[2], uniforms.model[3]);
    parameters->LiberaFluidReaction = FVector4f(uniforms.reaction[0], uniforms.reaction[1], uniforms.reaction[2], uniforms.reaction[3]);
    for (auto index = 0; index < 25; ++index)
    {
        const auto& value = uniforms.forceNodes[index];
        parameters->LiberaFluidForceNodes[index] = FVector4f(value[0], value[1], value[2], value[3]);
    }
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s", eventName), shader, parameters,
        FIntVector(FMath::DivideAndRoundUp(width, 8u), FMath::DivideAndRoundUp(height, 8u), 1));
}

struct FLiberaGpuPixelMaterial
{
    FTextureReferenceRHIRef PixelProgram, PixelTextures[LIBERA_PIXEL_MAX_TEXTURES];
    uint32 PixelCount = 0;
    int32 PixelOutput = 0;
    float PixelTime = 0, PixelEmission = 1;
};

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuRecordedFenceParameters, )
    RDG_BUFFER_ACCESS(Particles, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(CustomData, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(Registers, ERHIAccess::SRVCompute)
END_SHADER_PARAMETER_STRUCT()

// Existing single-generation payload. RDG consumers acquire this owner once,
// then register all payload resources from it. No slot reuse/selector yet.
void RetireRecordedParticleBuffers(TArray<TRefCountPtr<FRDGPooledBuffer>> buffers,
    TArray<FGPUFenceRHIRef> consumers = {}, liberafx::gpu::VerificationHostFrame::Frame host = {},
    std::shared_ptr<void> physicalBudget = {}, std::shared_ptr<void> materialLifetime = {});

// #274: particle resource sets alive (tests: a destroyed effect's GPU buffers are released, not left to GC).
void LiberaGpuCountParticleResources(int64 change);

struct FLiberaGpuParticleResources
{
    explicit FLiberaGpuParticleResources(std::shared_ptr<liberafx::gpu::GenerationEpoch> scopeEpoch,
        liberafx::gpu::GenerationTicket sourceTicket = {})
        : ScopeEpoch(MoveTemp(scopeEpoch)), SourceTicket(MoveTemp(sourceTicket))
    {
        LiberaGpuCountParticleResources(1);
    }
    void RetirePhysical() const
    {
        // Admission closes before the final CPU lease. Buffer destruction and
        // its GPU fence remain deferred until the last physical owner drops.
        Epoch->close();
    }
    ~FLiberaGpuParticleResources();
    FLiberaGpuParticleResources(const FLiberaGpuParticleResources&) = delete;
    auto operator=(const FLiberaGpuParticleResources&) -> FLiberaGpuParticleResources& = delete;
    // Own particles and custom data. A pooled system (#278, LiberaGpuPool.h) leaves both null and keeps them in its
    // PoolSlot: read them through ParticleBuffer / CustomBuffer, at ParticleBase.
    TRefCountPtr<FRDGPooledBuffer> Particles;
    TSharedPtr<FLiberaGpuPoolSlot, ESPMode::ThreadSafe> PoolSlot;
    auto ParticleBuffer() const -> const TRefCountPtr<FRDGPooledBuffer>&
    {
        return PoolSlot ? PoolSlot->Pool->Particles : Particles;
    }
    auto CustomBuffer() const -> const TRefCountPtr<FRDGPooledBuffer>&
    {
        return PoolSlot ? PoolSlot->Pool->CustomData : CustomData;
    }
    auto ParticleBase() const -> uint32 { return PoolSlot ? PoolSlot->ParticleBase() : 0u; }
    // #250 fixed-step render interpolation (render thread, LiberaGpuParticleBlend.cpp): the particles copied just before
    // the last step of an advance, and the mix of that copy and Particles the draw-side passes read while bBlended.
    TRefCountPtr<FRDGPooledBuffer> PreviousParticles, BlendedParticles;
    // #278: a pooled system's custom data copied beside BlendedParticles, so a draw reads both at base 0.
    TRefCountPtr<FRDGPooledBuffer> BlendedCustom;
    bool bBlended = false;
    // The particle buffer drawn: the blended one of a fixed-step effect that interpolates, else Particles.
    auto DrawnParticles() const -> const TRefCountPtr<FRDGPooledBuffer>&
    {
        return bBlended && BlendedParticles ? BlendedParticles : ParticleBuffer();
    }
    // The ParticleBase of DrawnParticles: the blended copy is the system's own.
    auto DrawnBase() const -> uint32 { return bBlended && BlendedParticles ? 0u : ParticleBase(); }
    // The custom data drawn with DrawnParticles, at DrawnBase.
    auto DrawnCustom() const -> const TRefCountPtr<FRDGPooledBuffer>&
    {
        return bBlended && BlendedParticles && PoolSlot && BlendedCustom ? BlendedCustom : CustomBuffer();
    }
    TRefCountPtr<FRDGPooledBuffer> CustomData;
    TRefCountPtr<FRDGPooledBuffer> Registers;
    TRefCountPtr<FRDGPooledBuffer> ExecutionTrace;
    // #175: the GPU Event Points copies (EventCopies x capacity) when a publish of the program has events.
    TRefCountPtr<FRDGPooledBuffer> Events;
    // #212: SpawnState (16 words, LbGpuEventSpawn.h) when the program spawns per GPU event.
    TRefCountPtr<FRDGPooledBuffer> SpawnState;
    // #399: brings SpawnState's dropped children back, 2-3 frames late: one copy at a time and only after a step that took
    // events (bEventsTaken), never waited for. EventSpawnDropsSeen: the last value read of this SpawnState.
    FLiberaGpuAsyncBufferReadback EventSpawnReadback;
    uint32 EventSpawnDropsSeen = 0;
    bool bEventSpawnReading = false, bEventsTaken = false;
    void ReadEventSpawnDrops(FRDGBuilder& graph, FRDGBufferRef spawnState, std::atomic<uint64>& drops);
    TRefCountPtr<FRDGPooledBuffer> IdentityIds, ExpectedBirths, ParticleReceipt, FrameSelector;
    // Shared immutable input refs, retained even if recording later aborts.
    TArray<TRefCountPtr<FRDGPooledBuffer>> RecordedPrograms;
    liberafx::gpu::VerificationHostFrame::Frame VerificationHost;
    std::shared_ptr<void> PhysicalBudget;
    std::shared_ptr<void> MaterialLifetime;
    uint64 RecordedScope = 0, RecordedNonce = 0;
    uint32 RecordedSourceSelector = 2;
    uint32 ExecutionPasses = 0;
    // This token belongs to the logical scope, not this physical payload. A
    // descendant keeps it alive after its source payload/state has retired.
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> ScopeEpoch;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> Epoch = std::make_shared<liberafx::gpu::GenerationEpoch>();
    // Scope revision used to record this candidate; never a source-owner Epoch.
    const liberafx::gpu::GenerationTicket SourceTicket;
    bool bWriteSealed = false;
    bool bStrictRetirement = false;
    mutable std::mutex ConsumerMutex;
    mutable TArray<FGPUFenceRHIRef> ConsumerFences;
    auto RegisterConsumer(const FGPUFenceRHIRef& fence) const -> bool;
};

// Const physical owner retained until the RDG consumer finishes CPU recording.
// RDG/RHI retention is still required afterwards; shared ownership is NOT a fence.
struct FLiberaGpuParticleConsumerLease final
{
    explicit FLiberaGpuParticleConsumerLease(TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> owner,
        liberafx::gpu::GenerationTicket selected = {}, uint32 selector = 0)
        : Owner(owner), Ticket(liberafx::gpu::captureGeneration(owner->Epoch)),
          ScopeTicket(owner->SourceTicket.origin ? owner->SourceTicket : liberafx::gpu::captureGeneration(owner->ScopeEpoch)),
          SelectedTicket(MoveTemp(selected)), Selector(selector)
    {
    }
    TSharedRef<const FLiberaGpuParticleResources, ESPMode::ThreadSafe> Owner;
    liberafx::gpu::GenerationTicket Ticket;
    liberafx::gpu::GenerationTicket ScopeTicket;
    const liberafx::gpu::GenerationTicket SelectedTicket;
    const uint32 Selector;
    auto IsCurrent() const -> bool
    {
        return Ticket.isCurrent() && ScopeTicket.origin == Owner->ScopeEpoch && ScopeTicket.isCurrent();
    }
    auto IsImmutable() const -> bool
    {
        return Owner->bWriteSealed;
    }
    auto CanSubmit() const -> bool;
    // Legacy rendering/readback share one acquisition boundary. Recorded
    // candidates remain private until a real completion/receipt commit exists.
    static auto AcquireLegacy(TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> owner)
        -> TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>
    {
        if (owner->bWriteSealed || owner->ParticleReceipt || owner->SourceTicket.origin)
        {
            return nullptr;
        }
        const auto lease = MakeShared<FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>(owner);
        if (!lease->CanSubmit()) return nullptr;
        return lease;
    }
    // Recording lease only: immutability is NOT proof of receipt status Ready
    // or GPU completion. Never use this to publish a candidate.
    static auto AcquireImmutable(TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> owner)
        -> TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>
    {
        if (!owner->bWriteSealed || owner->SourceTicket.origin != owner->ScopeEpoch ||
            !owner->SourceTicket.isCurrent() ||
            !liberafx::gpu::generationOpen(owner->Epoch))
        {
            return nullptr;
        }
        return MakeShared<FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>(owner);
    }
};

// Immutable selected cohort. std::atomic shared_ptr operations are the GT/RT
// publication boundary; TSharedPtr's reference counting is not that boundary.
struct FLiberaGpuSelectedFrame final
{
    liberafx::gpu::VerificationHostFrame::Frame Host;
    liberafx::gpu::VerificationTopologyFrame::Frame Topology;
    TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> Owner;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> Admission =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    liberafx::gpu::GenerationTicket Scope;
    std::array<uint32, 9> Receipt{};
    std::array<uint32, 9> RequiredReceipt{};
    uint32 Selector = 0, Cursor = 0, Frame = 0, SpawnTotal = 0, PendingBurst = 0;
    double Elapsed = 0, Remainder = 0;
    FLiberaGpuFrame Inputs;
    double InputRate = 0;
    uint32 InputBurst = 0;
    bool bDynamicInputRate = false;
    explicit FLiberaGpuSelectedFrame(TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> owner)
        : Owner(owner), Scope(liberafx::gpu::captureGeneration(owner->ScopeEpoch)) {}
};

inline auto CanSubmitLiberaGpuConsumer(
    const TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer) -> bool
{
    return consumer && consumer->CanSubmit();
}

inline auto LiberaGpuSelectedSelector(
    const TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer) -> uint32
{
    return consumer ? consumer->Selector : 0u;
}

inline auto RegisterLiberaGpuSelectedConsumer(
    const TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer,
    const FGPUFenceRHIRef& completion) -> bool
{
    return consumer && consumer->Selector != 0 && consumer->Owner->RegisterConsumer(completion);
}

struct FLiberaGpuState : FLiberaGpuPixelMaterial
{
    FLiberaGpuState() = default;
    FLiberaGpuState(const FLiberaGpuState&) = delete;
    auto operator=(const FLiberaGpuState&) -> FLiberaGpuState& = delete;
    // Enabled only by the private automation friend. No public playback toggle.
    std::atomic<bool> PrivateSelection{false};
    std::shared_ptr<const FLiberaGpuSelectedFrame> Selected;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> SelectionInputs =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    TMap<FString, FLiberaGpuPixelMaterial> RendererMaterials;
    int32 Capacity = 0;
    FString ProfileName;
    uint32 MaximumRegisters = 0;
    uint32 CustomFloatStride = 0;
    // #274 (docs/design/gpu-children.md): the instances of one template (the same asset) with no fallback run their
    // simulation steps in one dispatch per step (LiberaGpuDispatchBatches). BatchKey 0: never batched.
    uint64 BatchKey = 0;
    // #278: the system keeps its particles in a pool slot (set when the effect loads; batching on and no fallback).
    bool bPooled = false;
    std::atomic<uint32> StepsRecorded{0}; // #296: simulation steps recorded (render thread); tests compare it with the steps given
    liberafx::gpu_batch::Fallback BatchFallback = liberafx::gpu_batch::Fallback::Disabled;
    // #108, #469: the Constraints in the order they run (LiberaGpuConstraints.h) and the absolute spawn count it binds ids from.
    TArray<FLiberaGpuConstraints> Constraints;
    uint32 ConstraintSpawnTotal = 0;
    // #193: the solver's persistent Links buffer (4 + 9 x capacity words), filled before each Constraint.
    TRefCountPtr<FRDGPooledBuffer> ConstraintLinks;
    // Constructed once, never reassigned. GT cancellation must not read the
    // render-thread-selected ParticleResources (future adoption can replace it).
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> ScopeEpoch =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> ParticleResources =
        MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(ScopeEpoch);
    TArray<FLiberaGpuKernelPacket> Kernels;
    TArray<FLiberaGpuFlowStep> Flow;
    TArray<FLiberaGpuRenderTexture> Textures;
    // W6-2: Ribbon renderers of this program's particles, built on the GPU after each step.
    TArray<FLiberaGpuTopology> Topologies;
    // W6-3: World Field source through GPU readback; null when the program is not one.
    TUniquePtr<FLiberaGpuFieldReadback> FieldReadback;
    // Fluid Field (field-kinds.md §7.1): a tagged fluid's coarse grid readback; null otherwise.
    TUniquePtr<FLiberaGpuFluidFieldReadback> FluidField;
    // Particle Field (#120): one gather + readback per Field this program's particles feed.
    TArray<TUniquePtr<FLiberaGpuParticleFieldReadback>> ParticleFields;
    // #140: the Point Sets this program publishes (pointSetPublishes, in order); shared with the readers of its scope.
    TArray<TSharedPtr<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>> PointSetPublishes;
    // #175: a publish has Event Points, so the packets record events into the Events buffer.
    bool RecordsEvents() const;
    // The Events buffer's copies in capacities (0 without Event Points): 2, or 10 when a publish has broken links (#193).
    uint32 EventCopies() const;
    // #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of the Event Points set at scope
    // index EventSpawnSet (EventSpawnPerEvent 0: none); EventSpawnSeen = that set's snapshot count last taken.
    uint32 EventSpawnSet = 0, EventSpawnPerEvent = 0;
    uint64 EventSpawnSeen = 0;
    // #140 render thread: records every publish's snapshot from the particles of the last step and the topologies it
    // built; the particle lease is kept in `leases` until the graph executes.
    void AddPointSetSnapshotPasses(FRDGBuilder& graph, bool readBack,
        TArray<TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>>& leases);
    // Fluid 3D (docs/design/fluid-3d.md); null for particles and Fluid 2D.
    TUniquePtr<FLiberaGpuFluid3D> Volume;
    bool bCanonicalSimulation = false;
    FMatrix44f DrawTransform = FMatrix44f::Identity;
    // W7c: a program reading Scene Depth captures its view's depth after the base pass.
    bool bUsesSceneDepth = false;
    FLiberaGpuSceneDepth SceneDepth;
    // Effect world space for Render Graphs. Without a basis (standalone use) effect space is Unreal world space.
    bool bHasRenderBasis = false;
    liberafx::CoordinateBasis RenderBasis{};
    FMatrix44f EffectToHost = FMatrix44f::Identity;
    float UnitsPerMetre = 1;
    // #144 stage 5: the instance origin O (ULiberaGpuEffectRuntime::SetEffectOrigin), render thread copy. EffectToHost
    // and every host-space GPU position are relative to HostOrigin.
    FVector HostOrigin = FVector::ZeroVector;
    FVector EffectOrigin = FVector::ZeroVector;
    // Host-relative to translated world (camera-relative), computed in double then rounded once.
    FVector3f TranslatedOrigin(const FVector& preViewTranslation) const { return FVector3f(HostOrigin + preViewTranslation); }
    // #109: the tier + 1 of the last simulated frame (render thread), read by Render Graph dispatches.
    uint32 QualityTier = 0;
    FVector2f Finish = FVector2f::ZeroVector; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    // #128: the Render View token of the scope this program draws for (LiberaRenderViewTokens.h); 0 = every view.
    std::atomic<uint32> ViewToken{0};
    // #146/#185: the token of each quality / LOD entry of the scope (LiberaLodViews.h), by entry; set at spawn, before
    // the program renders, and replaced whole (render thread reads a snapshot).
    TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> LodTokens;
    FCriticalSection LodTokensLock;
    FLiberaGpuRenderView RenderView(const FSceneView& view, const FLiberaGpuFlowStep& step) const;
    /// The same Render View for a camera given directly (host world): GPU model instances are
    /// written once per frame for the player camera, not per view.
    FLiberaGpuRenderView RenderView(const FMatrix& inverseView, const FVector& origin, float time,
        const FLiberaGpuFlowStep& step, const FVector4d& hostProjection) const;
    TMap<FString, TRefCountPtr<FRDGPooledBuffer>> SpriteBuffers;
    FRDGBufferRef SpriteBuffer(FRDGBuilder &graph, const FLiberaGpuFlowStep &step);
    TArray<TRefCountPtr<FRDGPooledBuffer>> Programs;
    bool bFluid2D = false;
    liberafx::gpu::Fluid2DSettings FluidSettings;
    // A Flow Map: its texture, whether all of it is there (a streamed one may come in later), and the readers whose grid was made.
    FTextureReferenceRHIRef FluidTexture;
    std::atomic<bool> bFluidTextureWhole{false};
    uint32 FluidServed = 0;
    float FluidSizeScale = 100;
    FMatrix44f FluidLocalToWorld = FMatrix44f::Identity;
    bool bFluidVisible = true;
    double FluidDiscardedDelta = 0;
    TArray<TRefCountPtr<FRDGPooledBuffer>> FluidFields;
    // #123: the pooled grid set behind FluidFields and the outputs; returned on Stop or destruction.
    TUniquePtr<FLiberaFluidGridLease> FluidGrid;
    // The pool cap refused the grid: the fluid does not run (counted once, never retried).
    bool bFluidDropped = false;
    bool bFluidStarted = false; // the grids hold this fluid, not what the pool left in them
    // Effect space in Unreal world for pushing Fields.
    FMatrix44f FluidEffectToHost = FMatrix44f::Identity;
    // Tests: the pushing Field rows and word count of the last fluid step.
    liberafx::gpu::Fluid2DUniforms FluidLastUniforms{};
    TRefCountPtr<IPooledRenderTarget> FluidOutput;
    TRefCountPtr<IPooledRenderTarget> FluidFieldOutput;
    TRefCountPtr<IPooledRenderTarget> FluidColorOutput;
    double FluidSimulationTime = 0;
#if WITH_DEV_AUTOMATION_TESTS
    TArray<uint8> TestInitialParticles;
    uint32 TestTraceFirstOrdinal = 0;
#endif

    // Column vectors, as every matrix here: the plane of the fluid (surface units; x, y along it, z its height) to the host.
    // Top-down water lies flat, as in Unity and Godot: its y is the z of the effect, and its height the y.
    FMatrix44f FluidDomainToHost() const;
    // The next step of the fluid clears its grids and begins at time 0 (#391).
    void RestartFluid(FRHICommandListImmediate& commands);
    void DispatchFluid(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame);

    void Dispatch(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame);
    // #250 (LiberaGpuParticleBlend.cpp): copy the particles as the previous step (just before the last step of an
    // advance), and mix them with the last step by alpha for drawing (alpha < 0: draw the particles as they are).
    void CaptureRenderPrevious(FRHICommandListImmediate& commandList);
    void BlendRender(FRHICommandListImmediate& commandList, float alpha);
    void MixParticles(FRHICommandListImmediate& commandList, float alpha);
    // #277: a fixed-step effect: BlendRender follows its steps every frame and builds its drawn ribbons. Set by the first
    // one (render thread); the steps before it built their ribbons themselves.
    bool bBlendsRender = false;
    float TopologyTime = 0; // the time of the last step that built or advanced the topologies
    // Every topology's passes of one stage, at the Draw Matrices of now (LiberaGpuParticleBlend.cpp).
    // linkGroup: the link topologies that are built behind that many Constraints (#469); INDEX_NONE: all the other topologies.
    void AddTopologyPasses(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef drawn, float time, ELiberaGpuTopologyStage stage,
        int32 linkGroup = INDEX_NONE);

    // Private command-recording boundary, not a selectable playback mode.
    // Records a ParticleState receipt, NOT active-owner replacement, draw or CPU commit.
    auto RecordInactiveFrame(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame, FString& error,
        TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe> sourceOverride = nullptr,
        liberafx::gpu::VerificationHostFrame::Frame preparedHost = {},
        std::shared_ptr<void> physicalBudget = {})
        -> TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>;

    // The optional copy and all real interpreter passes share an RDG graph:
    // RDG tracks copy-destination -> UAV dependencies before spawn/update.
    auto DispatchParticles(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame,
        const TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> resourceOwner,
        const FLiberaGpuParticleResources* copySource = nullptr) -> bool;
    // The step's 35 FieldMappings rows and the textures of the four slots (one system and every slot of a batch).
    void PrepareSimulationInputs(const FLiberaGpuFrame& frame, FVector4f* rows, FRHITexture** textures);

};

// #274 (docs/design/gpu-children.md): one simulation step of one system, collected on the game thread between
// ULiberaGpuEffectRuntime::BeginGpuBatch and EndGpuBatch.
struct FLiberaGpuBatchEntry
{
    TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    FLiberaGpuFrame Frame;
    // #278: a state whose steps are collected also queues its #250 copy (before its last step) and mix (after it), so
    // they keep their place among its steps however late the scope records them. Step: a simulation step.
    enum class EKind : uint8 { Step, CapturePrevious, Blend } Kind = EKind::Step;
    float Alpha = -1;
};
// Game thread: queues a #250 copy or mix behind the state's collected steps; false when its steps are not collected
// (no open batch scope, or the state never joins one), so the caller enqueues it at once.
bool LiberaGpuQueueBatchedRenderStep(const TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>& state,
    FLiberaGpuBatchEntry::EKind kind, float alpha);
// Render thread: the k-th steps of the systems of one template (BatchKey) with two or more members run in one dispatch
// per kernel (their particles copied into one scratch pool and back); everything else dispatches as before, in order.
void LiberaGpuDispatchBatches(FRHICommandListImmediate& commandList, TArray<FLiberaGpuBatchEntry>&& entries);
// #309: ULiberaGpuEffectRuntime::SetGpuLiveOnly (render thread; LiberaGpuParticleDispatch.cpp).
extern bool GLiberaGpuLiveOnly;
// #336: ULiberaGpuEffectRuntime::SetGpuStaged (render thread; LiberaGpuModelRenderer.cpp).
extern bool GLiberaGpuStaged;

// The game thread publishes Selected and the render thread reads it. std::atomic_load/store on a shared_ptr are
// deprecated in C++20 (the MSVC STL warns), and std::atomic<std::shared_ptr> is missing from libc++, so the free
// functions stay behind these two helpers.
inline auto LiberaLoadSelected(const FLiberaGpuState& state) -> std::shared_ptr<const FLiberaGpuSelectedFrame>
{
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    return std::atomic_load(&state.Selected);
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

inline void LiberaStoreSelected(FLiberaGpuState& state, std::shared_ptr<const FLiberaGpuSelectedFrame> selected)
{
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    std::atomic_store(&state.Selected, std::move(selected));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

// In every build: GetNativeDraws reads drawn models back.
bool WaitForLiberaGpuReadback(FRHICommandListImmediate& commandList, FRHIGPUMemoryReadback& readback);

#if WITH_DEV_AUTOMATION_TESTS
auto ReadLiberaGpuSelectedDiagnostic(FRHICommandListImmediate& commands,
    const std::shared_ptr<const FLiberaGpuSelectedFrame>& selected, TArray<uint8>& bytes) -> bool;
#endif
