// GPU Model and Sprite Renderers (docs/design/gpu-particles.md, sprite-materials.md): an engine model,
// or the built-in quad with the sprite's material, at each live GPU particle, drawn with engine
// instancing. Per frame, in the GPU Scene update:
//   1. the step's Render Graph runs for the player camera (LiberaGpuRenderGraph.usf);
//   2. LiberaGpuModelInstances.usf or LiberaGpuSpriteInstances.usf (shader SDK) turns its outputs into
//      host instance rows and colour, plus for sprites the flipbook and time channels 4-19;
//      (#300: a renderer with material parameters also runs LiberaGpuInstanceParameters.usf);
//   3. LiberaGpuModelSceneWriter.usf writes them into the ISM primitive's GPU Scene instances
//      (the FScene::UpdatePrimitiveInstancesFromCompute pattern of Engine/Plugins/PCG).
#include "LiberaGpuState.h"
#include "LiberaGpuDrawBoxPass.h"
#include "LiberaGpuStages.h"
#include "LiberaGpuWork.h"
#include "Gpu/LiberaGpuModelPlaces.h"
#include "GPUSceneWriter.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneDesc.h"
#include "RenderGraphBlackboard.h"
#include "SceneInterface.h"
#include "Templates/RefCounting.h"
#include "liberafx/engine/Gpu/LbInstanceLayout.generated.h"
#include "liberafx/engine/Host/LbKeptLists.h"

#include <atomic>

static const uint32 kLbNoDrawnSlot = 0;

class FLiberaGpuModelSceneWriterCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelSceneWriterCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelSceneWriterCS, FGlobalShader);
    // #300: only a draw with material parameters runs the variant that writes them.
    class FParametersDim : SHADER_PERMUTATION_BOOL("LIBERA_PARAMETERS");
    // #340: only a sprite whose Procedural Material reads its particle's attributes.
    class FWordsDim : SHADER_PERMUTATION_BOOL("LIBERA_WORDS");
    // #625: 1 tells whether a model mirrors its mesh, 2 shows only those that do or only the others.
    class FShareDim : SHADER_PERMUTATION_INT("LIBERA_SHARE", 3);
    // #573: opaque and masked models also give the place of the frame before.
    class FPlacesDim : SHADER_PERMUTATION_BOOL("LIBERA_PLACES");
    using FPermutationDomain = TShaderPermutationDomain<FParametersDim, FWordsDim, FShareDim, FPlacesDim>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, LiberaPrimitiveId)
        SHADER_PARAMETER(uint32, LiberaInstanceCount)
        SHADER_PARAMETER(uint32, LiberaCustomDataCount)
        SHADER_PARAMETER(uint32, LiberaPayloadDataFlags)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaInstances)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaExtra)
        SHADER_PARAMETER(uint32, LiberaExtraVectors)
        // #151 fix 2b: a CPU sprite's particle index (channel 20, procedural materials) from the instance's drawn slot.
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaDrawnSlots)
        SHADER_PARAMETER(uint32, LiberaSlotVector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaParameters)
        SHADER_PARAMETER(uint32, LiberaParameterVectors)
        SHADER_PARAMETER(uint32, LiberaFirstParameterVector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaWordParticles)
        SHADER_PARAMETER(uint32, LiberaWordParticleBase)
        SHADER_PARAMETER(uint32, LiberaWordParticleLayout)
        SHADER_PARAMETER(uint32, LiberaFirstWordVector)
        SHADER_PARAMETER(uint32, LiberaWordVectors)
        SHADER_PARAMETER(uint32, LiberaShowsMirrored)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaMirrored)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaPlaceParticles)
        SHADER_PARAMETER(uint32, LiberaPlaceParticleBase)
        SHADER_PARAMETER(uint32, LiberaPlaceParticleLayout)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LiberaPlaceOrder)
        SHADER_PARAMETER(uint32, LiberaPlaceSorted)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaPlaceOf)
        SHADER_PARAMETER(uint32, LiberaPlaceHasOf)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaPlacesBefore)
        SHADER_PARAMETER(uint32, LiberaPlacesBeforeCount)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, LiberaPlacesNow)
        SHADER_PARAMETER(FVector3f, LiberaBeforeOriginHigh)
        SHADER_PARAMETER(FVector3f, LiberaBeforeOriginLow)
        // #144 stage 5: the instance origin O as a double-float (high + low); the instance rows are relative to it.
        SHADER_PARAMETER(FVector3f, LiberaOriginHigh)
        SHADER_PARAMETER(FVector3f, LiberaOriginLow)
        SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, GPUSceneWriterParameters)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        const auto permutation = FPermutationDomain(parameters.PermutationId);
        if (permutation.Get<FWordsDim>() && permutation.Get<FShareDim>() != 0) return false; // words are a sprite's
        if (permutation.Get<FWordsDim>() && permutation.Get<FPlacesDim>()) return false;
#if UE_VERSION_OLDER_THAN(5, 9, 0)
        return UseGPUScene(parameters.Platform);
#else
        return true; // UE 5.9 always has the GPU Scene (UseGPUScene is deprecated and returns true).
#endif
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
        environment.SetDefine(TEXT("USE_GPU_SCENE_DATA_RW"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuModelSceneWriterCS, "/LiberaGpu/Private/LiberaGpuModelSceneWriter.usf", "WriteInstances", SF_Compute);

static liberafx::gpu_work::InstancesInput InstancesInputOf(const FLiberaGpuFlowStep& step, int32 count, const FVector4f rows[6], bool sorted,
    uint32 particleBase)
{
    auto input = liberafx::gpu_work::InstancesInput{};
    input.count = uint32(count);
    input.particleBase = particleBase;
    input.particleLayout = step.ParticleLayout;
    input.outputStride = uint32(step.RenderStride);
    input.sorted = sorted;
    input.position = step.RenderPositionSlot;
    input.right = step.RenderRightSlot;
    input.up = step.RenderUpSlot;
    input.color = step.RenderColorSlot;
    FMemory::Memcpy(input.rows, rows, sizeof(input.rows));
    return input;
}

FRDGBufferRef AddLiberaGpuSpriteInstancesBuild(FRDGBuilder& graph, FRDGBufferRef timeline, const FLiberaGpuFlowStep& step,
    FRDGBufferSRVRef particles, FRDGBufferRef outputs, int32 count, int32 parts, const FVector4f rows[6], FRDGBufferRef instances,
    FRDGBufferSRVRef order, bool sorted, bool cpuSprite, FRDGBufferRef* drawnSlots, uint32 particleBase,
    FLiberaGpuStages* stages)
{
    auto input = InstancesInputOf(step, count, rows, sorted, particleBase);
    input.size = step.RenderSizeSlot;
    input.parts = uint32(parts);
    input.cpuSprite = cpuSprite;
    input.frameBlend = step.bFrameBlend;
    input.animation = step.bSpriteAnimation;
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto made = liberafx::gpu_work::addSpriteInstances(builder, input, {0, 1, 2, 3, timeline ? 4u : liberafx::gpu_work::kLbUnbound});
    const FLiberaGpuWorkInput given[]{{particles->GetParent(), particles}, {outputs, nullptr}, {order->GetParent(), order}, {instances, nullptr},
        {timeline, nullptr}};
    const auto buffers = AddLiberaGpuWork(graph, builder.view(), given, stages);
    if (drawnSlots) *drawnSlots = buffers[int32(made.drawnSlots)];
    return buffers[int32(made.channels)];
}

void AddLiberaGpuModelInstancesBuild(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FRDGBufferSRVRef particles,
    FRDGBufferRef outputs, int32 count, const FVector4f rows[6], FRDGBufferRef instances, FRDGBufferSRVRef order, bool sorted,
    uint32 particleBase, FLiberaGpuStages* stages)
{
    auto input = InstancesInputOf(step, count, rows, sorted, particleBase);
    input.zAxis = step.RenderZAxisSlot;
    input.scale = step.RenderScaleSlot;
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    liberafx::gpu_work::addModelInstances(builder, input, {0, 1, 2, 3});
    const FLiberaGpuWorkInput given[]{{particles->GetParent(), particles}, {outputs, nullptr}, {order->GetParent(), order}, {instances, nullptr}};
    AddLiberaGpuWork(graph, builder.view(), given, stages);
}

void LiberaGpuInstanceRows(const FLiberaGpuRenderView& render, bool sprite, FVector4f rows[6])
{
    const auto& host = render.EffectToHost;
    const auto inverse = sprite ? FMatrix44f::Identity : host.Inverse();
    for (auto row = 0; row < 3; ++row)
    {
        rows[row] = FVector4f(host.M[row][0], host.M[row][1], host.M[row][2], host.M[row][3]);
        rows[row + 3] = FVector4f(inverse.M[row][0], inverse.M[row][1], inverse.M[row][2], 0);
    }
}

void AddLiberaGpuInstanceSceneWrite(FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params, FRDGBufferRef instances,
    FRDGBufferRef extra, int32 instanceCount, const FVector& hostOrigin, FRDGBufferRef drawnSlots, FRDGBufferRef parameters,
    const FLiberaGpuFlowStep& step, const FLiberaGpuInstanceWords& words, const FLiberaGpuModelShare& share,
    const FLiberaGpuInstancePlaces& places)
{
    auto write = graph.AllocParameters<FLiberaGpuModelSceneWriterCS::FParameters>();
    write->LiberaPrimitiveId = params.PersistentPrimitiveId;
    write->LiberaInstanceCount = uint32(instanceCount);
    write->LiberaCustomDataCount = params.NumCustomDataFloats;
    write->LiberaPayloadDataFlags = params.PackedInstanceSceneDataFlags;
    write->LiberaInstances = graph.CreateSRV(instances);
    write->LiberaExtra = graph.CreateSRV(extra ? extra : instances);
    write->LiberaExtraVectors = extra ? liberafx::gpu::kLbSpriteChannelsRowCount : 0u;
    const auto hasWords = words.Vectors > 0 && words.Slots && words.Particles;
    const auto noSlots = [&graph]
    {
        return CreateStructuredBuffer(graph, TEXT("LiberaGpu.NoDrawnSlots"), sizeof(uint32), 1, &kLbNoDrawnSlot, sizeof(kLbNoDrawnSlot));
    };
    write->LiberaDrawnSlots = graph.CreateSRV(drawnSlots ? drawnSlots : hasWords ? words.Slots : noSlots());
    write->LiberaSlotVector = drawnSlots ? 1u : 0u;
    if (parameters)
    {
        write->LiberaParameters = graph.CreateSRV(parameters);
        write->LiberaParameterVectors = uint32(step.ParameterOffsets.Num());
        write->LiberaFirstParameterVector = uint32(step.ParameterFirstChannel) / 4u;
    }
    if (hasWords)
    {
        write->LiberaWordParticles = words.Particles;
        write->LiberaWordParticleBase = words.ParticleBase;
        write->LiberaWordParticleLayout = words.ParticleLayout;
        write->LiberaFirstWordVector = uint32(words.FirstVector);
        write->LiberaWordVectors = uint32(words.Vectors);
    }
    FLiberaGpuModelSceneWriterCS::FPermutationDomain permutation;
    permutation.Set<FLiberaGpuModelSceneWriterCS::FWordsDim>(hasWords);
    permutation.Set<FLiberaGpuModelSceneWriterCS::FParametersDim>(parameters != nullptr);
    const auto whole = share.Shows == FLiberaGpuModelShare::EShows::All;
    const auto mirrored = whole && share.Watch ? share.Watch->Look(graph) : nullptr;
    if (mirrored) write->LiberaMirrored = graph.CreateUAV(mirrored);
    write->LiberaShowsMirrored = share.Shows == FLiberaGpuModelShare::EShows::Mirrored ? 1u : 0u;
    permutation.Set<FLiberaGpuModelSceneWriterCS::FShareDim>(whole ? (mirrored ? 1 : 0) : 2);
    const auto hasPlaces = share.Places && places.Rows > 0;
    permutation.Set<FLiberaGpuModelSceneWriterCS::FPlacesDim>(hasPlaces);
    if (hasPlaces) // #573
    {
        const auto tables = share.Places->Begin(graph, places.Rows, hostOrigin, share.Frame);
        const auto none = [&graph]
        {
            static const uint32 nothing[4]{};
            return CreateStructuredBuffer(graph, TEXT("LiberaGpu.NoPlaces"), sizeof(nothing), 1, nothing, sizeof(nothing));
        };
        write->LiberaPlaceParticles = places.Particles;
        write->LiberaPlaceParticleBase = places.ParticleBase;
        write->LiberaPlaceParticleLayout = places.ParticleLayout;
        write->LiberaPlaceOrder = places.Order;
        write->LiberaPlaceSorted = places.bSorted ? 1u : 0u;
        write->LiberaPlaceOf = graph.CreateSRV(places.Of ? places.Of : none());
        write->LiberaPlaceHasOf = places.Of ? 1u : 0u;
        write->LiberaPlacesBefore = graph.CreateSRV(tables.Before ? tables.Before : none());
        write->LiberaPlacesBeforeCount = uint32(tables.BeforeRows);
        write->LiberaPlacesNow = graph.CreateUAV(tables.Now);
        const auto before = FDFVector3(tables.BeforeOrigin);
        write->LiberaBeforeOriginHigh = before.High;
        write->LiberaBeforeOriginLow = before.Low;
    }
    const auto origin = FDFVector3(hostOrigin);
    write->LiberaOriginHigh = origin.High;
    write->LiberaOriginLow = origin.Low;
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    write->GPUSceneWriterParameters = params.GPUWriteParams;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Write"),
        ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, TShaderMapRef<FLiberaGpuModelSceneWriterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel), permutation),
        write, FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(instanceCount, 64)));
    if (mirrored) share.Watch->Ask(graph, mirrored);
}

void AddLiberaGpuInstanceSceneHide(FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params, int32 instanceCount)
{
    if (instanceCount <= 0) return;
    const auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(instanceCount) * 4u),
        TEXT("LiberaGpu.HiddenInstances"));
    AddClearUAVPass(graph, graph.CreateUAV(instances), 0u);
    AddLiberaGpuInstanceSceneWrite(graph, params, instances, nullptr, instanceCount, FVector::ZeroVector, nullptr, nullptr, {});
}

TArray<FString> FLiberaGpuEffectRuntime::GetModelSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bModel) steps.Add(step.Id);
    return steps;
}

TArray<FString> FLiberaGpuEffectRuntime::GetSpriteSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && !step.bModel && !step.bMetaball && !step.MakesObjects()) steps.Add(step.Id);
    return steps;
}

int32 FLiberaGpuEffectRuntime::GetParticleCapacity() const
{
    return State ? State->Capacity : 0;
}

uint32 FLiberaGpuEffectRuntime::GetParticleBytes() const
{
    return State ? State->ParticleBytes() : 0;
}

int32 FLiberaGpuEffectRuntime::GetStepInstanceCount(const FString& flowId) const
{
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; }) : nullptr;
    if (!step) return 0;
    return State->Capacity * (!step->bModel && step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1);
}

bool GLiberaGpuStaged = true; // SetGpuStaged

namespace
{
// One pending scene write. The scene's write delegate holds it (FLiberaGpuInstanceWorkRef), so a write that will never run (a newer one
// took its place, the primitive or the scene is gone) is no longer built either. When nobody holds it, it goes back to the pool: a frame
// like the one before makes none (#388).
struct FLiberaGpuInstanceWork
{
    std::atomic<int32> Users{0};
    std::atomic<uint64> Serial{0}; // another one each time it is taken from the pool
    uint64 Update = 0; // render thread: the GPU Scene update that has built it, and where (FLiberaGpuInstanceStages)
    int32 Built = INDEX_NONE;
    const FSceneInterface* Scene = nullptr; // compared only
    // #274: weak, so a stopped effect's state and particle buffers go at once; the scene runs the write when it next
    // updates GPU Scene (a scene that is not drawn keeps it pending), which must not keep them alive.
    TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    FString FlowId;
    FMatrix CameraInverseView = FMatrix::Identity;
    FVector CameraOrigin = FVector::ZeroVector;
    FVector4d CameraProjection = FVector4d(0, 0, 0, 0);
    int32 Instances = 0; // of the primitive: every slot and sprite part
    int32 WordFirstVector = 0, WordVectors = 0; // #340
    TOptional<FLiberaGpuDrawBoxPlace> Box; // #413

    void AddRef() { Users.fetch_add(1, std::memory_order_release); } // Serial is seen before the first user
    void Release();
};
using FLiberaGpuInstanceWorkRef = TRefCountPtr<FLiberaGpuInstanceWork>;

void ForgetLiberaGpuInstanceWorks(TArray<FLiberaGpuInstanceWork*>&& works);

// As many as are pending at once; after a peak it gives them back by Core's rule for kept lists. Never destroyed: a scene may drop its
// writes after this module's statics are gone.
struct FLiberaGpuInstanceWorkPool
{
    FCriticalSection Lock;
    TArray<FLiberaGpuInstanceWork*> Free;
    liberafx::KeptLists Kept; // game thread, as the three below
    int32 Made = 0;
    int32 Peak = 0; // held at once since the frame began: at its start alone, the writes of the last one are often back already
    uint64 Frame = 0;

    static FLiberaGpuInstanceWorkPool& Get()
    {
        static auto& pool = *new FLiberaGpuInstanceWorkPool;
        return pool;
    }

    // Game thread, once a frame.
    void GiveBack()
    {
        const auto used = Peak;
        Peak = 0;
        constexpr auto size = sizeof(FLiberaGpuInstanceWork);
        if (!Kept.frame(liberafx::KeptLists::wide(Made * size, used * size))) return;
        auto spare = TArray<FLiberaGpuInstanceWork*>{};
        {
            FScopeLock lock(&Lock);
            while (!Free.IsEmpty() && Made - spare.Num() > used) spare.Add(Free.Pop(EAllowShrinking::No));
            Free.Shrink();
        }
        Made -= spare.Num();
        LiberaGpuCountInstanceWork(0, -spare.Num());
        ForgetLiberaGpuInstanceWorks(MoveTemp(spare));
    }

    // Game thread.
    FLiberaGpuInstanceWorkRef Take()
    {
        if (Frame != GFrameCounter)
        {
            Frame = GFrameCounter;
            GiveBack();
        }
        static std::atomic<uint64> serial{0};
        auto* work = static_cast<FLiberaGpuInstanceWork*>(nullptr);
        {
            FScopeLock lock(&Lock);
            if (!Free.IsEmpty()) work = Free.Pop(EAllowShrinking::No);
            Peak = FMath::Max(Peak, Made - Free.Num() + (work ? 0 : 1));
        }
        if (!work)
        {
            work = new FLiberaGpuInstanceWork;
            ++Made;
            LiberaGpuCountInstanceWork(1, 1);
        }
        work->Serial = ++serial; // before the first user: a pending entry of its last life never matches a live one
        return FLiberaGpuInstanceWorkRef(work);
    }
};

void FLiberaGpuInstanceWork::Release()
{
    if (Users.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    State.Reset();
    Box.Reset();
    FlowId.Reset(); // keeps its memory
    Update = 0;
    auto& pool = FLiberaGpuInstanceWorkPool::Get();
    FScopeLock lock(&pool.Lock);
    pool.Free.Add(this);
}

// A write that may be gone.
struct FLiberaGpuPendingInstances
{
    FLiberaGpuInstanceWork* Work = nullptr; // can always be read: the pool deletes one only after it has left the list (Forget...)
    uint64 Serial = 0;

    bool IsValid() const { return Work->Users.load(std::memory_order_acquire) > 0 && Work->Serial.load() == Serial; }

    FLiberaGpuInstanceWorkRef Pin() const
    {
        for (auto users = Work->Users.load(std::memory_order_acquire); users > 0;)
        {
            if (!Work->Users.compare_exchange_weak(users, users + 1, std::memory_order_acq_rel)) continue;
            auto held = FLiberaGpuInstanceWorkRef(Work, false); // takes over the user just added
            return Work->Serial.load() == Serial ? held : FLiberaGpuInstanceWorkRef{};
        }
        return {};
    }
};

// The instance buffers of one write; Instances is null when there is nothing to draw.
struct FLiberaGpuBuiltInstances
{
    TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    const FLiberaGpuFlowStep* Step = nullptr;
    FRDGBufferRef Instances = nullptr, Extra = nullptr, Parameters = nullptr;
    FLiberaGpuInstanceWords Words;
    FLiberaGpuInstancePlaces Places; // #573, models
    int32 Count = 0;
};

// Writes whose instances an earlier write of the same GPU Scene update has built. It lives as long as that update's graph, in its memory.
struct FLiberaGpuInstanceStages
{
    uint64 Update = 0; // which one it is; 0: just made
    TArray<FLiberaGpuBuiltInstances, FRDGArrayAllocator> Built;
};

}
RDG_REGISTER_BLACKBOARD_STRUCT(FLiberaGpuInstanceStages);

namespace
{
TArray<FLiberaGpuPendingInstances> GLiberaGpuPendingInstances; // render thread

// Deletes works that nobody holds. The commands that added them to the pending list are before this one, so none can come after it.
void ForgetLiberaGpuInstanceWorks(TArray<FLiberaGpuInstanceWork*>&& works)
{
    ENQUEUE_RENDER_COMMAND(LiberaGpuForgetInstances)([works = MoveTemp(works)](FRHICommandListImmediate&)
    {
        GLiberaGpuPendingInstances.RemoveAll([](const auto& item) { return !item.IsValid(); });
        for (auto* work : works) delete work;
    });
}

// The Render Graph, the sort and the instances of one write: graph passes of its own, or dispatches in stages.
FLiberaGpuBuiltInstances BuildLiberaGpuInstances(FRDGBuilder& graph, const FLiberaGpuInstanceWork& work, FLiberaGpuStages* stages)
{
    const auto state = work.State.Pin();
    if (!state) return {};
    const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == work.FlowId; });
    const auto count = state->Capacity;
    if (!step || count <= 0) return {};
    // Write only from the particles of the current scope, not from a sealed or adopted buffer.
    const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
    if (!consumer || !consumer->Owner->ParticleBuffer()) return {};
    if (stages) stages->Begin(graph, work.Instances);
    const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
    const auto particleBase = consumer->Owner->DrawnBase(); // #278
    const auto render = state->RenderView(work.CameraInverseView, work.CameraOrigin, *step, work.CameraProjection);
    const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, count, render, GMaxRHIFeatureLevel,
        *state->ProfileName, particleBase, stages);
    if (!outputs) return {};
    const auto sprite = !step->bModel;
    const auto parts = sprite && step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1;
    auto built = FLiberaGpuBuiltInstances{};
    built.State = state;
    built.Step = step;
    built.Count = count * parts;
    built.Instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(liberafx::gpu::kLbDrawnRowBytes, uint32(built.Count) * liberafx::gpu::kLbInstanceRowCount),
        sprite ? TEXT("LiberaGpu.SpriteInstances") : TEXT("LiberaGpu.ModelInstances"));
    FVector4f rows[6];
    LiberaGpuInstanceRows(render, sprite, rows);
    auto sorted = false;
    const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, *step, render.View, sorted, nullptr,
        particleBase, stages);
    if (sprite)
    {
        built.Extra = AddLiberaGpuSpriteInstancesBuild(graph, state->SpriteBuffer(graph, *step), *step, particles, outputs, count,
            parts, rows, built.Instances, order, sorted, false, work.WordVectors > 0 ? &built.Words.Slots : nullptr, particleBase, stages);
        if (built.Words.Slots)
        {
            built.Words.Particles = particles;
            built.Words.ParticleBase = particleBase;
            built.Words.ParticleLayout = state->ParticleLayout;
            built.Words.FirstVector = work.WordFirstVector;
            built.Words.Vectors = work.WordVectors;
        }
    }
    else
    {
        AddLiberaGpuModelInstancesBuild(graph, *step, particles, outputs, count, rows, built.Instances, order, sorted, particleBase,
            stages);
        built.Places = {particles, particleBase, state->ParticleLayout, order, sorted, nullptr, count};
        if (stages && sorted) stages->AddResult(order->GetParent());
    }
    built.Parameters = AddLiberaGpuInstanceParameters(graph, *step, outputs, render.EffectToHost, count, parts, false, order, sorted, stages); // #300
    if (stages)
        for (auto* buffer : {built.Instances, built.Extra, built.Parameters, built.Words.Slots}) stages->AddResult(buffer);
    return built;
}

// The instances of work, from the stages it shares with other pending writes of its scene. The first write of a group builds
// the whole group; a write alone has the passes it had without stages.
FLiberaGpuBuiltInstances TakeLiberaGpuInstances(FRDGBuilder& graph, const FLiberaGpuInstanceWorkRef& work)
{
    static auto updates = uint64(0); // render thread
    auto& shared = graph.Blackboard.GetOrCreate<FLiberaGpuInstanceStages>();
    if (shared.Update == 0) shared.Update = ++updates;
    if (work->Update == shared.Update)
    {
        work->Update = 0; // a second run in this update builds again
        return MoveTemp(shared.Built[work->Built]);
    }
    auto group = TArray<FLiberaGpuInstanceWorkRef, FRDGArrayAllocator>{};
    group.Add(work);
    auto total = int64(work->Instances);
    GLiberaGpuPendingInstances.RemoveAll([&](const auto& item)
    {
        const auto other = item.Pin();
        if (!other || other == work) return true;
        if (!GLiberaGpuStaged || other->Scene != work->Scene || total + other->Instances > kLbStageGroupInstances) return false;
        total += other->Instances;
        group.Add(other);
        return true;
    });
    const auto measure = [&graph](const FLiberaGpuInstanceWork& item, const FLiberaGpuBuiltInstances& instances) // #413
    {
        if (item.Box && instances.Instances)
            AddLiberaGpuDrawBoxPass(graph, *item.Box, instances.State.Get(), instances.Instances, instances.Count,
                instances.State->HostOrigin);
    };
    if (group.Num() == 1)
    {
        auto result = BuildLiberaGpuInstances(graph, *work, nullptr);
        measure(*work, result);
        return result;
    }
    auto stages = FLiberaGpuStages{};
    const auto first = shared.Built.Num();
    shared.Built.Reserve(first + group.Num());
    for (const auto& item : group)
    {
        item->Built = shared.Built.Add(BuildLiberaGpuInstances(graph, *item, &stages));
        item->Update = shared.Update;
    }
    stages.Flush(graph);
    for (const auto& item : group) measure(*item, shared.Built[item->Built]);
    work->Update = 0;
    return MoveTemp(shared.Built[first]);
}
}

bool FLiberaGpuEffectRuntime::WriteModelInstances(FSceneInterface* scene, FPrimitiveSceneDesc* primitive,
    const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection,
    int32 wordFirstVector, int32 wordVectors, const FLiberaGpuDrawBoxPlace* box, const FLiberaGpuModelShare& share)
{
    check(IsInGameThread());
    if (!State || !scene || !primitive || !primitive->GetSceneProxy() || !bIsPlaying ||
        !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.Kind == TEXT("RenderSprite"); }))
        return false;
    const auto work = FLiberaGpuInstanceWorkPool::Get().Take();
    work->Scene = scene;
    work->State = State;
    work->FlowId.Append(flowId); // it is empty, with the memory of its last life
    work->CameraInverseView = cameraInverseView;
    work->CameraOrigin = cameraOrigin;
    work->CameraProjection = cameraProjection;
    work->Instances = GetStepInstanceCount(flowId);
    work->WordFirstVector = wordFirstVector;
    work->WordVectors = wordVectors;
    if (box) work->Box = *box;
    ENQUEUE_RENDER_COMMAND(LiberaGpuPendingInstances)(
        [pending = FLiberaGpuPendingInstances{work.GetReference(), work->Serial.load()}](FRHICommandListImmediate&)
    {
        // A scene that is not drawn takes nothing from the list: drop what was replaced before the array would grow.
        if (GLiberaGpuPendingInstances.Num() == GLiberaGpuPendingInstances.Max())
            GLiberaGpuPendingInstances.RemoveAll([](const auto& item) { return !item.IsValid(); });
        GLiberaGpuPendingInstances.Add(pending);
    });
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [work, share](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE)) return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.RendererInstances");
        const auto built = TakeLiberaGpuInstances(graph, work);
        if (built.Instances)
            AddLiberaGpuInstanceSceneWrite(graph, params, built.Instances, built.Extra, built.Count, built.State->HostOrigin, nullptr,
                built.Parameters, *built.Step, built.Words, share, built.Places);
        else // #335: a write without particles shows nothing, instead of the instances of an earlier frame.
            AddLiberaGpuInstanceSceneHide(graph, params, work->Instances);
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    return true;
}

FLiberaRenderTargetGpuSource FLiberaGpuEffectRuntime::GetRenderTargetSpriteSource(const FString& flowId) const
{
    check(IsInGameThread());
    if (!State || !bIsPlaying) return {};
    auto state = State.ToSharedRef();
    return [state, flowId](FRDGBuilder& graph, const FSceneView& view, FLiberaRenderTargetGpuInstances& output,
        FLiberaGpuStages* stages) -> bool
    {
        const auto* step = state->Flow.FindByPredicate([&](const auto& item)
            { return item.Id == flowId && item.Kind == TEXT("RenderSprite") && !item.bModel && !item.bMetaball && !item.MakesObjects(); });
        const auto count = state->Capacity;
        if (!step || count <= 0) return false;
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return false;
        const auto parts = step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1;
        if (stages) stages->Begin(graph, count * parts); // #336
        RDG_EVENT_SCOPE(graph, "LiberaGpu.RenderTargetSprites");
        const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
        const auto particleBase = consumer->Owner->DrawnBase(); // #278
        // The Render Graph for this view's camera (a camera-facing quad faces every view it is drawn in).
        const auto render = state->RenderView(view, *step);
        const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, count, render, view.GetFeatureLevel(), *state->ProfileName,
            particleBase, stages);
        if (!outputs) return false;
        FVector4f rows[6];
        LiberaGpuInstanceRows(render, true, rows);
        const auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count * parts) * 4u),
            TEXT("LiberaGpu.RenderTargetSpriteInstances"));
        auto sorted = false;
        const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, *step, render.View, sorted, nullptr,
            particleBase, stages);
        output.Custom = AddLiberaGpuSpriteInstancesBuild(graph, state->SpriteBuffer(graph, *step), *step, particles, outputs,
            count, parts, rows, instances, order, sorted, false, nullptr, particleBase, stages);
        if (stages)
            for (auto* buffer : {instances, output.Custom}) stages->AddResult(buffer);
        output.Instances = instances;
        output.Count = uint32(count * parts);
        output.CustomStride = liberafx::gpu::kLbSpriteChannelsRowCount;
        output.Capacity = uint32(count);
        output.Origin = state->HostOrigin;
        return true;
    };
}
