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
#include "GPUSceneWriter.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneDesc.h"
#include "RenderGraphBlackboard.h"
#include "SceneInterface.h"

class FLiberaGpuModelInstancesCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelInstancesCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelInstancesCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuModelInstances (gpu-model-instances).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaGpuModelParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuModelOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuModelInstances)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LiberaGpuModelOrder)
        SHADER_PARAMETER(uint32, LiberaGpuModelCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuModelParticleBase) // #278: the system's first particle in its pool
        SHADER_PARAMETER(uint32, LiberaGpuModelParticleLayout) // #394: 0 or the layout word of uploaded CPU particles
        SHADER_PARAMETER(uint32, LiberaGpuModelOutputStride)
        SHADER_PARAMETER(FUintVector4, LiberaGpuModelSlots)
        SHADER_PARAMETER(FUintVector4, LiberaGpuModelMoreSlots)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuModelRows, [6])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuModelInstancesCS, "/LiberaGpu/Private/LiberaGpuModelInstances.usf", "Instances", SF_Compute);

class FLiberaGpuSpriteInstancesCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuSpriteInstancesCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuSpriteInstancesCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuSpriteInstances (gpu-sprite-instances).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaGpuSpriteParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuSpriteOutputs)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaGpuSpriteTimeline)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuSpriteInstances)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuSpriteCustom)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LiberaGpuSpriteOrder)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuSpriteDrawnSlots)
        SHADER_PARAMETER(uint32, LiberaGpuSpriteCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuSpriteParticleBase) // #278: the system's first particle in its pool
        SHADER_PARAMETER(uint32, LiberaGpuSpriteParticleLayout) // #394: 0 or the layout word of uploaded CPU particles
        SHADER_PARAMETER(uint32, LiberaGpuSpriteOutputStride)
        SHADER_PARAMETER(FUintVector4, LiberaGpuSpriteSlots)
        SHADER_PARAMETER(FUintVector4, LiberaGpuSpriteMoreSlots)
        SHADER_PARAMETER(FUintVector4, LiberaGpuSpriteSpriteInfo)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuSpriteRows, [6])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuSpriteInstancesCS, "/LiberaGpu/Private/LiberaGpuSpriteInstances.usf", "Instances", SF_Compute);

LIBERA_GPU_STAGE_PASS(FLiberaGpuModelInstancesStagePass, FLiberaGpuModelInstancesCS::FParameters)
LIBERA_GPU_STAGE_PASS(FLiberaGpuSpriteInstancesStagePass, FLiberaGpuSpriteInstancesCS::FParameters)

static const uint32 kLbNoDrawnSlot = 0;

class FLiberaGpuModelSceneWriterCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelSceneWriterCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelSceneWriterCS, FGlobalShader);
    // #300: only a draw with material parameters runs the variant that writes them.
    class FParametersDim : SHADER_PERMUTATION_BOOL("LIBERA_PARAMETERS");
    // #340: only a sprite whose Procedural Material reads its particle's attributes.
    class FWordsDim : SHADER_PERMUTATION_BOOL("LIBERA_WORDS");
    using FPermutationDomain = TShaderPermutationDomain<FParametersDim, FWordsDim>;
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
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaWordCustom)
        SHADER_PARAMETER(uint32, LiberaWordParticleBase)
        SHADER_PARAMETER(uint32, LiberaWordStride)
        SHADER_PARAMETER(uint32, LiberaFirstWordVector)
        SHADER_PARAMETER(uint32, LiberaWordVectors)
        // #144 stage 5: the instance origin O as a double-float (high + low); the instance rows are relative to it.
        SHADER_PARAMETER(FVector3f, LiberaOriginHigh)
        SHADER_PARAMETER(FVector3f, LiberaOriginLow)
        SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, GPUSceneWriterParameters)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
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

FRDGBufferRef AddLiberaGpuSpriteInstancesBuild(FRDGBuilder& graph, FRDGBufferRef timeline, const FLiberaGpuFlowStep& step,
    FRDGBufferSRVRef particles, FRDGBufferRef outputs, int32 count, int32 parts, const FVector4f rows[6], FRDGBufferRef instances,
    FRDGBufferSRVRef order, bool sorted, bool cpuSprite, FRDGBufferRef* drawnSlots, uint32 particleBase,
    FLiberaGpuStages* stages)
{
    const auto instanceCount = count * parts;
    auto extra = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(instanceCount) * 4u), TEXT("LiberaGpu.SpriteChannels"));
    if (!timeline)
    {
        const auto zero = FVector4f(0, 0, 0, 0);
        timeline = CreateStructuredBuffer(graph, TEXT("LiberaGpu.NoSpriteTimeline"), sizeof(FVector4f), 1, &zero, sizeof(zero));
    }
    auto build = graph.AllocParameters<FLiberaGpuSpriteInstancesCS::FParameters>();
    build->LiberaGpuSpriteParticles = particles;
    build->LiberaGpuSpriteOutputs = graph.CreateSRV(outputs);
    build->LiberaGpuSpriteTimeline = graph.CreateSRV(timeline);
    build->LiberaGpuSpriteInstances = graph.CreateUAV(instances);
    build->LiberaGpuSpriteCustom = graph.CreateUAV(extra);
    build->LiberaGpuSpriteOrder = order;
    // The slot each instance draws; Unreal's materials read the instance's own data, so only the kernel writes it.
    const auto slots = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(instanceCount)), TEXT("LiberaGpu.SpriteDrawnSlots"));
    build->LiberaGpuSpriteDrawnSlots = graph.CreateUAV(slots);
    if (drawnSlots) *drawnSlots = slots;
    build->LiberaGpuSpriteCapacity = uint32(count);
    build->LiberaGpuSpriteParticleBase = particleBase; // #278
    build->LiberaGpuSpriteParticleLayout = step.ParticleLayout;
    build->LiberaGpuSpriteOutputStride = uint32(step.RenderStride);
    build->LiberaGpuSpriteSlots = FUintVector4(step.RenderPositionSlot, step.RenderRightSlot, step.RenderUpSlot, 0);
    build->LiberaGpuSpriteMoreSlots = FUintVector4(step.RenderSizeSlot, step.RenderColorSlot, cpuSprite ? 1u : 0u, 0);
    build->LiberaGpuSpriteSpriteInfo = FUintVector4(uint32(parts), step.bFrameBlend ? 1u : 0u, step.bSpriteAnimation ? 1u : 0u, sorted ? 1u : 0u);
    for (auto row = 0; row < 6; ++row) build->LiberaGpuSpriteRows[row] = rows[row];
    AddLiberaGpuStageDispatch<FLiberaGpuSpriteInstancesStagePass>(graph, stages, ELiberaGpuStage::SpriteInstances, 0,
        RDG_EVENT_NAME("LiberaGpu.SpriteInstances.Build"),
        TShaderMapRef<FLiberaGpuSpriteInstancesCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), build,
        FIntVector(FMath::DivideAndRoundUp(instanceCount, 64), 1, 1));
    return extra;
}

void AddLiberaGpuModelInstancesBuild(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FRDGBufferSRVRef particles,
    FRDGBufferRef outputs, int32 count, const FVector4f rows[6], FRDGBufferRef instances, FRDGBufferSRVRef order, bool sorted,
    uint32 particleBase, FLiberaGpuStages* stages)
{
    auto build = graph.AllocParameters<FLiberaGpuModelInstancesCS::FParameters>();
    build->LiberaGpuModelParticles = particles;
    build->LiberaGpuModelOutputs = graph.CreateSRV(outputs);
    build->LiberaGpuModelInstances = graph.CreateUAV(instances);
    build->LiberaGpuModelOrder = order;
    build->LiberaGpuModelCapacity = uint32(count);
    build->LiberaGpuModelParticleBase = particleBase; // #278
    build->LiberaGpuModelParticleLayout = step.ParticleLayout;
    build->LiberaGpuModelOutputStride = uint32(step.RenderStride);
    build->LiberaGpuModelSlots = FUintVector4(step.RenderPositionSlot, step.RenderRightSlot, step.RenderUpSlot, step.RenderZAxisSlot);
    build->LiberaGpuModelMoreSlots = FUintVector4(step.RenderScaleSlot, step.RenderColorSlot, sorted ? 1u : 0u, 0);
    for (auto row = 0; row < 6; ++row) build->LiberaGpuModelRows[row] = rows[row];
    AddLiberaGpuStageDispatch<FLiberaGpuModelInstancesStagePass>(graph, stages, ELiberaGpuStage::ModelInstances, 0,
        RDG_EVENT_NAME("LiberaGpu.ModelInstances.Build"),
        TShaderMapRef<FLiberaGpuModelInstancesCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), build,
        FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1));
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
    const FLiberaGpuFlowStep& step, const FLiberaGpuInstanceWords& words)
{
    auto write = graph.AllocParameters<FLiberaGpuModelSceneWriterCS::FParameters>();
    write->LiberaPrimitiveId = params.PersistentPrimitiveId;
    write->LiberaInstanceCount = uint32(instanceCount);
    write->LiberaCustomDataCount = params.NumCustomDataFloats;
    write->LiberaPayloadDataFlags = params.PackedInstanceSceneDataFlags;
    write->LiberaInstances = graph.CreateSRV(instances);
    write->LiberaExtra = graph.CreateSRV(extra ? extra : instances);
    write->LiberaExtraVectors = extra ? 4u : 0u;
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
        write->LiberaWordCustom = words.Custom ? words.Custom : graph.CreateSRV(noSlots());
        write->LiberaWordParticleBase = words.ParticleBase;
        write->LiberaWordStride = words.Custom ? words.Stride : 0u;
        write->LiberaFirstWordVector = uint32(words.FirstVector);
        write->LiberaWordVectors = uint32(words.Vectors);
    }
    FLiberaGpuModelSceneWriterCS::FPermutationDomain permutation;
    permutation.Set<FLiberaGpuModelSceneWriterCS::FWordsDim>(hasWords);
    permutation.Set<FLiberaGpuModelSceneWriterCS::FParametersDim>(parameters != nullptr);
    const auto origin = FDFVector3(hostOrigin);
    write->LiberaOriginHigh = origin.High;
    write->LiberaOriginLow = origin.Low;
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    write->GPUSceneWriterParameters = params.GPUWriteParams;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Write"),
        ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, TShaderMapRef<FLiberaGpuModelSceneWriterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel), permutation),
        write, FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(instanceCount, 64)));
}

void AddLiberaGpuInstanceSceneHide(FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params, int32 instanceCount)
{
    if (instanceCount <= 0) return;
    const auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(instanceCount) * 4u),
        TEXT("LiberaGpu.HiddenInstances"));
    AddClearUAVPass(graph, graph.CreateUAV(instances), 0u);
    AddLiberaGpuInstanceSceneWrite(graph, params, instances, nullptr, instanceCount, FVector::ZeroVector, nullptr, nullptr, {});
}

TArray<FString> ULiberaGpuEffectRuntime::GetModelSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bModel) steps.Add(step.Id);
    return steps;
}

TArray<FString> ULiberaGpuEffectRuntime::GetSpriteSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && !step.bModel && !step.bMetaball && !step.bDecal) steps.Add(step.Id);
    return steps;
}

int32 ULiberaGpuEffectRuntime::GetParticleCapacity() const
{
    return State ? State->Capacity : 0;
}

int32 ULiberaGpuEffectRuntime::GetStepInstanceCount(const FString& flowId) const
{
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; }) : nullptr;
    if (!step) return 0;
    return State->Capacity * (!step->bModel && step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1);
}

bool GLiberaGpuStaged = true; // SetGpuStaged

namespace
{
// One pending scene write. The scene's write delegate owns it, so a write that will never run (a newer one took its
// place, the primitive or the scene is gone) is no longer built either.
struct FLiberaGpuInstanceWork
{
    const FSceneInterface* Scene = nullptr; // compared only
    // #274: weak, so a stopped effect's state and particle buffers go at once; the scene runs the write when it next
    // updates GPU Scene (a scene that is not drawn keeps it pending), which must not keep them alive.
    TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    FString FlowId;
    FMatrix CameraInverseView = FMatrix::Identity;
    FVector CameraOrigin = FVector::ZeroVector;
    FVector4d CameraProjection = FVector4d(0, 0, 0, 0);
    float Time = 0;
    int32 Instances = 0; // of the primitive: every slot and sprite part
    int32 WordFirstVector = 0, WordVectors = 0; // #340
    TOptional<FLiberaGpuDrawBoxPlace> Box; // #413
};

// The instance buffers of one write; Instances is null when there is nothing to draw.
struct FLiberaGpuBuiltInstances
{
    TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    const FLiberaGpuFlowStep* Step = nullptr;
    FRDGBufferRef Instances = nullptr, Extra = nullptr, Parameters = nullptr;
    FLiberaGpuInstanceWords Words;
    int32 Count = 0;
};

// Writes whose instances an earlier write of the same GPU Scene update has built (it lives as long as that update's graph).
struct FLiberaGpuInstanceStages
{
    TMap<const FLiberaGpuInstanceWork*, FLiberaGpuBuiltInstances> Built;
};

}
RDG_REGISTER_BLACKBOARD_STRUCT(FLiberaGpuInstanceStages);

namespace
{
TArray<TWeakPtr<FLiberaGpuInstanceWork, ESPMode::ThreadSafe>> GLiberaGpuPendingInstances; // render thread

// The Render Graph, the sort and the instances of one write: graph passes of its own, or dispatches in stages.
FLiberaGpuBuiltInstances BuildLiberaGpuInstances(FRDGBuilder& graph, const FLiberaGpuInstanceWork& work, FLiberaGpuStages* stages)
{
    const auto state = work.State.Pin();
    if (!state) return {};
    const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == work.FlowId; });
    const auto count = state->Capacity;
    if (!step || count <= 0) return {};
    // Write only from the particles of the current scope, not from a sealed or adopted buffer.
    const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
    if (!consumer || !consumer->Owner->ParticleBuffer()) return {};
    if (stages) stages->Begin(graph, work.Instances);
    const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
    const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
    const auto particleBase = consumer->Owner->DrawnBase(); // #278
    const auto render = state->RenderView(work.CameraInverseView, work.CameraOrigin, work.Time, *step, work.CameraProjection);
    const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, GMaxRHIFeatureLevel,
        *state->ProfileName, particleBase, stages);
    if (!outputs) return {};
    const auto sprite = !step->bModel;
    const auto parts = sprite && step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1;
    auto built = FLiberaGpuBuiltInstances{};
    built.State = state;
    built.Step = step;
    built.Count = count * parts;
    built.Instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(built.Count) * 4u),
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
            built.Words.Custom = customData;
            built.Words.ParticleBase = particleBase;
            built.Words.Stride = state->CustomFloatStride;
            built.Words.FirstVector = work.WordFirstVector;
            built.Words.Vectors = work.WordVectors;
        }
    }
    else
    {
        AddLiberaGpuModelInstancesBuild(graph, *step, particles, outputs, count, rows, built.Instances, order, sorted, particleBase,
            stages);
    }
    built.Parameters = AddLiberaGpuInstanceParameters(graph, *step, outputs, render.EffectToHost, count, parts, false, order, sorted, stages); // #300
    if (stages)
        for (auto* buffer : {built.Instances, built.Extra, built.Parameters, built.Words.Slots}) stages->AddResult(buffer);
    return built;
}

// The instances of work, from the stages it shares with other pending writes of its scene. The first write of a group builds
// the whole group; a write alone has the passes it had without stages.
FLiberaGpuBuiltInstances TakeLiberaGpuInstances(FRDGBuilder& graph,
    const TSharedRef<FLiberaGpuInstanceWork, ESPMode::ThreadSafe>& work)
{
    auto& built = graph.Blackboard.GetOrCreate<FLiberaGpuInstanceStages>().Built;
    auto result = FLiberaGpuBuiltInstances{};
    if (built.RemoveAndCopyValue(&work.Get(), result)) return result;
    auto group = TArray<TSharedRef<FLiberaGpuInstanceWork, ESPMode::ThreadSafe>>{work};
    auto total = int64(work->Instances);
    GLiberaGpuPendingInstances.RemoveAll([&](const auto& item)
    {
        const auto other = item.Pin();
        if (!other || other == work) return true;
        if (!GLiberaGpuStaged || other->Scene != work->Scene || total + other->Instances > kLbStageGroupInstances) return false;
        total += other->Instances;
        group.Add(other.ToSharedRef());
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
        result = BuildLiberaGpuInstances(graph, *work, nullptr);
        measure(*work, result);
        return result;
    }
    auto stages = FLiberaGpuStages{};
    for (const auto& item : group) built.Add(&item.Get(), BuildLiberaGpuInstances(graph, *item, &stages));
    stages.Flush(graph);
    for (const auto& item : group) measure(*item, built.FindChecked(&item.Get()));
    built.RemoveAndCopyValue(&work.Get(), result);
    return result;
}
}

bool ULiberaGpuEffectRuntime::WriteModelInstances(FSceneInterface* scene, FPrimitiveSceneDesc* primitive,
    const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection,
    float time, int32 wordFirstVector, int32 wordVectors, const FLiberaGpuDrawBoxPlace* box)
{
    check(IsInGameThread());
    if (!State || !scene || !primitive || !primitive->GetSceneProxy() || !bIsPlaying ||
        !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.Kind == TEXT("RenderSprite"); }))
        return false;
    const auto work = MakeShared<FLiberaGpuInstanceWork, ESPMode::ThreadSafe>();
    work->Scene = scene;
    work->State = State;
    work->FlowId = flowId;
    work->CameraInverseView = cameraInverseView;
    work->CameraOrigin = cameraOrigin;
    work->CameraProjection = cameraProjection;
    work->Time = time;
    work->Instances = GetStepInstanceCount(flowId);
    work->WordFirstVector = wordFirstVector;
    work->WordVectors = wordVectors;
    if (box) work->Box = *box;
    ENQUEUE_RENDER_COMMAND(LiberaGpuPendingInstances)(
        [pending = TWeakPtr<FLiberaGpuInstanceWork, ESPMode::ThreadSafe>(work)](FRHICommandListImmediate&)
    {
        // A scene that is not drawn takes nothing from the list: drop what was replaced before the array would grow.
        if (GLiberaGpuPendingInstances.Num() == GLiberaGpuPendingInstances.Max())
            GLiberaGpuPendingInstances.RemoveAll([](const auto& item) { return !item.IsValid(); });
        GLiberaGpuPendingInstances.Add(pending);
    });
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [work](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE)) return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.RendererInstances");
        const auto built = TakeLiberaGpuInstances(graph, work);
        if (built.Instances)
            AddLiberaGpuInstanceSceneWrite(graph, params, built.Instances, built.Extra, built.Count, built.State->HostOrigin, nullptr,
                built.Parameters, *built.Step, built.Words);
        else // #335: a write without particles shows nothing, instead of the instances of an earlier frame.
            AddLiberaGpuInstanceSceneHide(graph, params, work->Instances);
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    return true;
}

FLiberaRenderTargetGpuSource ULiberaGpuEffectRuntime::GetRenderTargetSpriteSource(const FString& flowId) const
{
    check(IsInGameThread());
    if (!State || !bIsPlaying) return {};
    auto state = State.ToSharedRef();
    return [state, flowId](FRDGBuilder& graph, const FSceneView& view, FLiberaRenderTargetGpuInstances& output,
        FLiberaGpuStages* stages) -> bool
    {
        // Private selected verification draws through its own path; render targets use the shared particles.
        if (state->PrivateSelection.load()) return false;
        const auto* step = state->Flow.FindByPredicate([&](const auto& item)
            { return item.Id == flowId && item.Kind == TEXT("RenderSprite") && !item.bModel && !item.bMetaball && !item.bDecal; });
        const auto count = state->Capacity;
        if (!step || count <= 0) return false;
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return false;
        const auto parts = step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1;
        if (stages) stages->Begin(graph, count * parts); // #336
        RDG_EVENT_SCOPE(graph, "LiberaGpu.RenderTargetSprites");
        const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
        const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
        const auto particleBase = consumer->Owner->DrawnBase(); // #278
        // The Render Graph for this view's camera (a camera-facing quad faces every view it is drawn in).
        const auto render = state->RenderView(view, *step);
        const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, view.GetFeatureLevel(), *state->ProfileName,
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
        output.CustomStride = 4;
        output.Capacity = uint32(count);
        output.Origin = state->HostOrigin;
        return true;
    };
}
