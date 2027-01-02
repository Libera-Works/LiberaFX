// GPU particle runtime (private): per-program render-thread state (FLiberaGpuState), particle
// resources and consumer leases. Shared by the runtime, its verification and the automation tests.
#pragma once
#include "LiberaGpuAsyncReadback.h"
#include "LiberaGpuFluid3D.h"
#include "LiberaGpuSceneDepth.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuPool.h"
#include "LiberaGpuTopology.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include <atomic>

struct FLiberaGpuState;

// A step of a frame of Core's (LbGpuFrame.h) on the render thread, to which the whole frame belongs until it is given back (LiberaGpuFrames.cpp).
struct FLiberaGpuStep
{
    const LiberaGpuFrame* Frame = nullptr;
    const LiberaGpuFrameStep* Step = nullptr;
    const TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>* States = nullptr; // by LiberaGpuFrame::systems
    uint64 Picture = 0; // the frame of the engine for which it runs

    TConstArrayView<uint32> Words() const { return {Frame->words + Step->worldFields, int32(Step->worldFieldWords)}; }
    float* Mappings() const { return Frame->mappings + Step->mappings; } // kLbGpuFieldMappingRowCount rows
};

inline bool IsFiniteAffineDrawTransform(const FMatrix44f& matrix)
{
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
            if (!FMath::IsFinite(matrix.M[row][column])) return false;
    return FMath::Abs(matrix.M[3][0]) <= 1e-5f && FMath::Abs(matrix.M[3][1]) <= 1e-5f &&
        FMath::Abs(matrix.M[3][2]) <= 1e-5f && FMath::Abs(matrix.M[3][3] - 1) <= 1e-5f;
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
    std::shared_ptr<const liberafx::gpu_payload::FluidField> FluidField;
    TStrongObjectPtr<UTexture2D> Texture; // of a Flow Map

    // Domain metres (shallow water lies flat) -> surface units -> host -> effect.
    static FMatrix44f DomainToHost(const FMatrix44f& localToWorld, uint32 model)
    {
        auto matrix = localToWorld;
        if (model == 2)
            for (auto row = 0; row < 4; ++row) Swap(matrix.M[row][1], matrix.M[row][2]);
        return matrix;
    }
    static FMatrix44f DomainToEffect(const FMatrix44f& domainToHost, const FMatrix44f& effectToHost, float sizeScale)
    {
        auto scale = FMatrix44f::Identity;
        scale.M[0][0] = scale.M[1][1] = scale.M[2][2] = sizeScale;
        return effectToHost.Inverse() * domainToHost * scale;
    }
};

struct FLiberaGpuPixelMaterial
{
    FTextureReferenceRHIRef PixelProgram, PixelTextures[LIBERA_PIXEL_MAX_TEXTURES];
    uint32 PixelCount = 0;
    int32 PixelOutput = 0;
    float PixelTime = 0, PixelEmission = 1;
};

// #274: particle resource sets alive (tests: a destroyed effect's GPU buffers are released, not left to GC).
LIBERAGPURUNTIME_API void LiberaGpuCountParticleResources(int64 change);

struct LIBERAGPURUNTIME_API FLiberaGpuParticleResources
{
    explicit FLiberaGpuParticleResources(std::shared_ptr<liberafx::gpu::GenerationEpoch> scopeEpoch)
        : ScopeEpoch(MoveTemp(scopeEpoch))
    {
        LiberaGpuCountParticleResources(1);
    }
    void RetirePhysical() const
    {
        // Admission closes before the final CPU lease; the buffers go when the last owner drops.
        Epoch->close();
    }
    ~FLiberaGpuParticleResources();
    FLiberaGpuParticleResources(const FLiberaGpuParticleResources&) = delete;
    auto operator=(const FLiberaGpuParticleResources&) -> FLiberaGpuParticleResources& = delete;
    // Own particles. A pooled system (#278, LiberaGpuPool.h) leaves them null and keeps them in its
    // PoolSlot: read them through ParticleBuffer, at ParticleBase.
    TRefCountPtr<FRDGPooledBuffer> Particles;
    TSharedPtr<FLiberaGpuPoolSlot, ESPMode::ThreadSafe> PoolSlot;
    auto ParticleBuffer() const -> const TRefCountPtr<FRDGPooledBuffer>&
    {
        return PoolSlot ? PoolSlot->Chunk->Particles : Particles;
    }
    auto ParticleBase() const -> uint32 { return PoolSlot ? PoolSlot->ParticleBase() : 0u; }
    bool bStepped = false; // a step was recorded; a pooled system can have its slot before
    // #250 fixed-step render interpolation (render thread, LiberaGpuParticleBlend.cpp): the particles copied just before
    // the last step of an advance, and the mix of that copy and Particles the draw-side passes read while bBlended.
    TRefCountPtr<FRDGPooledBuffer> PreviousParticles, BlendedParticles;
    bool bBlended = false;
    // The particle buffer drawn: the blended one of a fixed-step effect that interpolates, else Particles.
    auto DrawnParticles() const -> const TRefCountPtr<FRDGPooledBuffer>&
    {
        return bBlended && BlendedParticles ? BlendedParticles : ParticleBuffer();
    }
    // The ParticleBase of DrawnParticles: the blended copy is the system's own.
    auto DrawnBase() const -> uint32 { return bBlended && BlendedParticles ? 0u : ParticleBase(); }
    TRefCountPtr<FRDGPooledBuffer> Registers;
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
    // This token belongs to the logical scope, not to these buffers.
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> ScopeEpoch;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> Epoch = std::make_shared<liberafx::gpu::GenerationEpoch>();
};

// Const physical owner retained until the RDG consumer finishes CPU recording.
// RDG/RHI retention is still required afterwards; shared ownership is NOT a fence.
struct LIBERAGPURUNTIME_API FLiberaGpuParticleConsumerLease final
{
    explicit FLiberaGpuParticleConsumerLease(TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> owner)
        : Owner(owner), Ticket(liberafx::gpu::captureGeneration(owner->Epoch)),
          ScopeTicket(liberafx::gpu::captureGeneration(owner->ScopeEpoch))
    {
    }
    TSharedRef<const FLiberaGpuParticleResources, ESPMode::ThreadSafe> Owner;
    liberafx::gpu::GenerationTicket Ticket;
    liberafx::gpu::GenerationTicket ScopeTicket;
    auto IsCurrent() const -> bool
    {
        return Ticket.isCurrent() && ScopeTicket.origin == Owner->ScopeEpoch && ScopeTicket.isCurrent();
    }
    auto CanSubmit() const -> bool;
    // Every draw and read-back of the particles begins here; unset once the scope or the buffers are closed. A value of the
    // caller, not an object on the heap: every drawn system takes one or more in a frame (#388).
    static auto Acquire(TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> owner)
        -> TOptional<FLiberaGpuParticleConsumerLease>
    {
        auto lease = TOptional<FLiberaGpuParticleConsumerLease>(InPlace, owner);
        if (!lease->CanSubmit()) lease.Reset();
        return lease;
    }
};

struct LIBERAGPURUNTIME_API FLiberaGpuState : FLiberaGpuPixelMaterial
{
    FLiberaGpuState() = default;
    FLiberaGpuState(const FLiberaGpuState&) = delete;
    auto operator=(const FLiberaGpuState&) -> FLiberaGpuState& = delete;
    TMap<FString, FLiberaGpuPixelMaterial> RendererMaterials;
    int32 Capacity = 0;
    FString ProfileName;
    uint32 MaximumRegisters = 0;
    // #225: which rows a particle of this program has (LbGpuLayout.generated.h). Every step of Flow has the same word.
    uint32 ParticleLayout = liberafx::gpu::kLbGpuFullParticleLayout;
    uint32 ParticleBytes() const { return liberafx::gpu::gpuParticleBytes(ParticleLayout); }
    // #278: the system keeps its particles in a pool slot (set when the effect loads; batching on and no fallback).
    bool bPooled = false;
    std::atomic<uint32> StepsRecorded{0}; // #296: simulation steps recorded (render thread); tests compare it with the steps given
    liberafx::gpu_batch::Fallback BatchFallback = liberafx::gpu_batch::Fallback::Disabled;
    // #193: the solver's persistent Links buffer (4 + 9 x capacity words), filled before each Constraint.
    TRefCountPtr<FRDGPooledBuffer> ConstraintLinks;
    // Constructed once, never reassigned: the game thread closes it without reading ParticleResources.
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> ScopeEpoch =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> ParticleResources =
        MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(ScopeEpoch);
    FLiberaGpuEffect::FProgram Program; // Core's, read in place; null for a fluid
    TArray<FLiberaGpuFlowStep> Flow;
    TArray<FLiberaGpuRenderTexture> Textures;
    // W6-2: Ribbon renderers of this program's particles, built on the GPU after each step.
    TArray<FLiberaGpuTopology> Topologies;
    // What the CPU reads of the particles after each step, or of the cells of a Fluid 3D: points for World Fields (W6-3) and grids for
    // Particle Fields (#120). Set before the state is shared; Core's locks are between the threads.
    TArray<std::shared_ptr<liberafx::gpu::GpuSource>> Sources;
    void AddSourcePasses(FRDGBuilder& graph, FRDGBufferRef particles);
    // Fluid Field (field-kinds.md §7.1): a tagged fluid's coarse grid; null otherwise.
    TUniquePtr<FLiberaGpuFluidField> FluidField;
    // #140: the Point Sets this program publishes (pointSetPublishes, in order); shared with the readers of its scope.
    TArray<TSharedPtr<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>> PointSetPublishes;
    // #175: a publish has Event Points, so the packets record events into the Events buffer.
    // The Events buffer's copies in capacities (0 without Event Points): 2, or 10 when a publish has broken links (#193).
    uint32 EventCopies() const;
    // #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of the Event Points set at scope
    // index EventSpawnSet (EventSpawnPerEvent 0: none). Core says which step takes them.
    uint32 EventSpawnSet = 0, EventSpawnPerEvent = 0;
    TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> EventSpawnDrops; // #399 where dropped children are counted; may be null
    // #140 render thread: records every publish's snapshot from the particles of the last step and the topologies it
    // built; the particle lease is kept in `leases` until the graph executes.
    void AddPointSetSnapshotPasses(FRDGBuilder& graph, bool last,
        TArray<FLiberaGpuParticleConsumerLease>& leases);
    // Fluid 3D (docs/design/fluid-3d.md); null for particles and Fluid 2D.
    TUniquePtr<FLiberaGpuFluid3D> Volume;
    // The render thread takes these from each frame (TakeFrame): simulation space -> effect space, and further down QualityTier to ScopeTime.
    FMatrix44f Draw = FMatrix44f::Identity;
    void TakeFrame(const LiberaGpuFrame& frame, const LiberaGpuFrameSystem& system);
    // W7c: a program reading Scene Depth captures its view's depth after the base pass.
    bool bUsesSceneDepth = false;
    FLiberaGpuSceneDepth SceneDepth;
    // Effect world space for Render Graphs. Without a basis (standalone use) effect space is Unreal world space.
    bool bHasRenderBasis = false;
    liberafx::CoordinateBasis RenderBasis{};
    FMatrix44f EffectToHost = FMatrix44f::Identity;
    float UnitsPerMetre = 1;
    // #144 stage 5: the instance origin O (FLiberaGpuEffectRuntime::SetEffectOrigin), render thread copy. EffectToHost
    // and every host-space GPU position are relative to HostOrigin.
    FVector HostOrigin = FVector::ZeroVector;
    FVector EffectOrigin = FVector::ZeroVector;
    // Host-relative to translated world (camera-relative), computed in double then rounded once.
    FVector3f TranslatedOrigin(const FVector& preViewTranslation) const { return FVector3f(HostOrigin + preViewTranslation); }
    // #109: the tier + 1, read by Render Graph dispatches.
    uint32 QualityTier = 0;
    FVector2f Finish = FVector2f::ZeroVector; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    std::array<float, liberafx::ScopeClock::kLbShared> Clock{}; // #562: ScopeClock::shared
    float ScopeTime = 0; // #368: the seconds its scope has run: Time in its Render Graphs and topologies, not the time of the world
    // #128: the Render View token of the scope this program draws for (LiberaRenderViewTokens.h); 0 = every view.
    std::atomic<uint32> ViewToken{0};
    // #146/#185: the token of each quality / LOD entry of the scope (LiberaLodViews.h), by entry; set at spawn, before
    // the program renders, and replaced whole (render thread reads a snapshot).
    TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> LodTokens;
    FCriticalSection LodTokensLock;
    FLiberaGpuRenderView RenderView(const FSceneView& view, const FLiberaGpuFlowStep& step) const;
    /// The same Render View for a camera given directly (host world): GPU model instances are
    /// written once per frame for the player camera, not per view.
    FLiberaGpuRenderView RenderView(const FMatrix& inverseView, const FVector& origin,
        const FLiberaGpuFlowStep& step, const FVector4d& hostProjection) const;
    TMap<FString, TRefCountPtr<FRDGPooledBuffer>> SpriteBuffers;
    FRDGBufferRef SpriteBuffer(FRDGBuilder &graph, const FLiberaGpuFlowStep &step);
    TArray<TRefCountPtr<FRDGPooledBuffer>> Programs;
    bool bFluid2D = false;
    liberafx::gpu::Fluid2DSettings FluidSettings;
    liberafx::gpu_work::Fluid2DWork FluidWork; // of its steps so far; {} starts it anew
    // A Flow Map: its texture, and whether all of it is there (a streamed one may come in later).
    FTextureReferenceRHIRef FluidTexture;
    std::atomic<bool> bFluidTextureWhole{false};
    float FluidSizeScale = 100;
    FMatrix44f FluidLocalToWorld = FMatrix44f::Identity;
    bool bFluidVisible = true;
    TArray<TRefCountPtr<FRDGPooledBuffer>> FluidFields;
    // #123: the pooled grid set behind FluidFields and the outputs; returned on Stop or destruction.
    TUniquePtr<FLiberaFluidGridLease> FluidGrid;
    // The pool cap refused the grid: the fluid does not run (counted once, never retried).
    bool bFluidDropped = false;
    std::atomic<bool> bFluidLeftOut{false}; // the cap did it; the game thread takes it for Core
    std::atomic<bool> bFluidHeldBack{false}; // #622: it waited for room on the graphics card; as above
    // Effect space in Unreal world for pushing Fields.
    FMatrix44f FluidEffectToHost = FMatrix44f::Identity;
    // Tests: the pushing Field rows and word count of the last fluid step.
    liberafx::gpu::Fluid2DUniforms FluidLastUniforms{};
    TRefCountPtr<IPooledRenderTarget> FluidOutput;
    TRefCountPtr<IPooledRenderTarget> FluidFieldOutput;
    TRefCountPtr<IPooledRenderTarget> FluidColorOutput;

    // Column vectors, as every matrix here: the plane of the fluid (surface units; x, y along it, z its height) to the host.
    // Top-down water lies flat, as in Unity and Godot: its y is the z of the effect, and its height the y.
    FMatrix44f FluidDomainToHost() const;
    // The next step of the fluid clears its grids and begins at time 0 (#391).
    void RestartFluid(FRHICommandListImmediate& commands);
    // A step of a Fluid 2D or 3D. 0 seconds: its textures and its water are there before anybody samples them.
    void StepFluid(FRHICommandListImmediate& commandList, double delta, TConstArrayView<uint32> worldFields, uint64 picture = 0); // 0: for a delta of 0

    void Dispatch(FRHICommandListImmediate& commandList, const FLiberaGpuStep& step);
    // Its quality tier stops it (#231): no particle, event or Point Set is left, and a fluid begins anew with its next step. Buffers,
    // materials, renderers and view hooks stay (#258), so stopping and resuming allocates nothing.
    void Clear(FRHICommandListImmediate& commandList);
    // #250 (LiberaGpuParticleBlend.cpp): copy the particles as the previous step (just before the last step of an
    // advance), and mix them with the last step by alpha for drawing (alpha < 0: draw the particles as they are).
    void CaptureRenderPrevious(FRHICommandListImmediate& commandList);
    void BlendRender(FRHICommandListImmediate& commandList, float alpha);
    void MixParticles(FRHICommandListImmediate& commandList, float alpha);
    // #277: BlendRender follows its steps in every frame and builds its drawn ribbons. Since the first one (render thread); the steps
    // before it built their ribbons themselves.
    bool bBlendsRender = false;
    // Every topology's passes of one stage, at the Draw Matrices of now (LiberaGpuParticleBlend.cpp).
    // linkGroup: the link topologies that are built behind that many Constraints (#469); INDEX_NONE: all the other topologies.
    void AddTopologyPasses(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef drawn, ELiberaGpuTopologyStage stage,
        int32 linkGroup = INDEX_NONE);

    // One simulation step: every pass of it is in one RDG graph.
    auto DispatchParticles(FRHICommandListImmediate& commandList, const FLiberaGpuStep& step,
        const TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> resourceOwner) -> bool;
    // Whether these resources still take a step: Stop and reset revoke the scope, and a replaced set is retired.
    auto IsOpen(const FLiberaGpuParticleResources& resources) const -> bool;
    // The first thing of a step: it changes the live scope. False when that is not open.
    auto BeginStep(const FLiberaGpuParticleResources& resources) -> bool;
    // #278: a pooled system has its slot before its first step; without one it steps on buffers of its own.
    auto NeedsPoolSlot() const -> bool;
    void TakePoolSlot(FRDGBuilder& graph);
    void BindPrograms(FRDGBuilder& graph);
    // The textures of the four slots, and into the step's rows where the picture of a slot with the scene depth is (one system and every
    // slot of a batch).
    void PrepareSimulationInputs(const FLiberaGpuStep& step, FRHITexture** textures);
    void DispatchFluid(FRHICommandListImmediate& commandList, double delta, TConstArrayView<uint32> worldFields);
};

// #274, #278 (docs/design/gpu-children.md): a step of a system that shares a pool, or its #250 copy before its last step or mix after it. They
// wait until the frames of the world are there (LiberaGpuFrames.cpp), which hold the state and the step.
struct FLiberaGpuBatchEntry
{
    FLiberaGpuState* State = nullptr;
    FLiberaGpuStep Step;
    enum class EKind : uint8 { Step, CapturePrevious, Blend } Kind = EKind::Step;
    float Alpha = -1;
};
// Render thread: runs the entries; Core's gpu_batch::StepOrder says which systems step together.
void LiberaGpuDispatchBatches(FRHICommandListImmediate& commandList, const TArray<FLiberaGpuBatchEntry>& entries);

// Work of the render thread that reads the particles of this frame: also after the steps that still wait for the other effects of the world.
void LiberaGpuAfterSteps(TUniqueFunction<void(FRHICommandListImmediate&)>&& work);

// #388: lists that go from the game thread to the render thread. One comes back empty with its memory, so there are as many as frames
// under way.
template <class T>
struct TLiberaGpuReturnedLists
{
    FCriticalSection Lock;
    TArray<TArray<T>> Free;

    static TLiberaGpuReturnedLists& Get()
    {
        static auto& lists = *new TLiberaGpuReturnedLists; // never destroyed: a command may still give one back at exit
        return lists;
    }
    TArray<T> Take()
    {
        FScopeLock lock(&Lock);
        return Free.IsEmpty() ? TArray<T>{} : Free.Pop(EAllowShrinking::No);
    }
    void GiveBack(TArray<T>&& list)
    {
        list.Reset(); // outside the lock: it may drop the last owner of a state
        FScopeLock lock(&Lock);
        Free.Add(MoveTemp(list));
    }
};
// #309: FLiberaGpuEffectRuntime::SetGpuLiveOnly (render thread; LiberaGpuParticleDispatch.cpp).
extern bool GLiberaGpuLiveOnly;
// #336: FLiberaGpuEffectRuntime::SetGpuStaged (render thread; LiberaGpuModelRenderer.cpp).
extern bool GLiberaGpuStaged;

// In every build: GetNativeDraws reads drawn models back.
LIBERAGPURUNTIME_API bool WaitForLiberaGpuReadback(FRHICommandListImmediate& commandList, FRHIGPUMemoryReadback& readback);
