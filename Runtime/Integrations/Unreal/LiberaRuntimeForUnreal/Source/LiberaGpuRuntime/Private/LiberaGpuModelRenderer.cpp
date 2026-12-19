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
#include "GPUSceneWriter.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneDesc.h"
#include "SceneInterface.h"

class FLiberaGpuModelInstancesCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelInstancesCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelInstancesCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Runtime/Shared/Shaders/GpuModelInstances (gpu-model-instances).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaParticle>, LiberaGpuModelParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuModelOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuModelInstances)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LiberaGpuModelOrder)
        SHADER_PARAMETER(uint32, LiberaGpuModelCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuModelParticleBase) // #278: the system's first particle in its pool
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
        // Generated from Runtime/Shared/Shaders/GpuSpriteInstances (gpu-sprite-instances).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaParticle>, LiberaGpuSpriteParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuSpriteOutputs)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaGpuSpriteTimeline)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuSpriteInstances)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuSpriteCustom)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LiberaGpuSpriteOrder)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuSpriteDrawnSlots)
        SHADER_PARAMETER(uint32, LiberaGpuSpriteCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuSpriteParticleBase) // #278: the system's first particle in its pool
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

static const uint32 kLbNoDrawnSlot = 0;

class FLiberaGpuModelSceneWriterCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelSceneWriterCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelSceneWriterCS, FGlobalShader);
    // #300: only a draw with material parameters runs the variant that writes them.
    class FParametersDim : SHADER_PERMUTATION_BOOL("LIBERA_PARAMETERS");
    using FPermutationDomain = TShaderPermutationDomain<FParametersDim>;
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
    FRDGBufferSRVRef order, bool sorted, bool cpuSprite, FRDGBufferRef* drawnSlots, uint32 particleBase)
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
    build->LiberaGpuSpriteOutputStride = uint32(step.RenderStride);
    build->LiberaGpuSpriteSlots = FUintVector4(step.RenderPositionSlot, step.RenderRightSlot, step.RenderUpSlot, 0);
    build->LiberaGpuSpriteMoreSlots = FUintVector4(step.RenderSizeSlot, step.RenderColorSlot, cpuSprite ? 1u : 0u, 0);
    build->LiberaGpuSpriteSpriteInfo = FUintVector4(uint32(parts), step.bFrameBlend ? 1u : 0u, step.bSpriteAnimation ? 1u : 0u, sorted ? 1u : 0u);
    for (auto row = 0; row < 6; ++row) build->LiberaGpuSpriteRows[row] = rows[row];
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.SpriteInstances.Build"),
        TShaderMapRef<FLiberaGpuSpriteInstancesCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), build,
        FIntVector(FMath::DivideAndRoundUp(instanceCount, 64), 1, 1));
    return extra;
}

void AddLiberaGpuModelInstancesBuild(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FRDGBufferSRVRef particles,
    FRDGBufferRef outputs, int32 count, const FVector4f rows[6], FRDGBufferRef instances, FRDGBufferSRVRef order, bool sorted,
    uint32 particleBase)
{
    auto build = graph.AllocParameters<FLiberaGpuModelInstancesCS::FParameters>();
    build->LiberaGpuModelParticles = particles;
    build->LiberaGpuModelOutputs = graph.CreateSRV(outputs);
    build->LiberaGpuModelInstances = graph.CreateUAV(instances);
    build->LiberaGpuModelOrder = order;
    build->LiberaGpuModelCapacity = uint32(count);
    build->LiberaGpuModelParticleBase = particleBase; // #278
    build->LiberaGpuModelOutputStride = uint32(step.RenderStride);
    build->LiberaGpuModelSlots = FUintVector4(step.RenderPositionSlot, step.RenderRightSlot, step.RenderUpSlot, step.RenderZAxisSlot);
    build->LiberaGpuModelMoreSlots = FUintVector4(step.RenderScaleSlot, step.RenderColorSlot, sorted ? 1u : 0u, 0);
    for (auto row = 0; row < 6; ++row) build->LiberaGpuModelRows[row] = rows[row];
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Build"),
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
    const FLiberaGpuFlowStep& step)
{
    auto write = graph.AllocParameters<FLiberaGpuModelSceneWriterCS::FParameters>();
    write->LiberaPrimitiveId = params.PersistentPrimitiveId;
    write->LiberaInstanceCount = uint32(instanceCount);
    write->LiberaCustomDataCount = params.NumCustomDataFloats;
    write->LiberaPayloadDataFlags = params.PackedInstanceSceneDataFlags;
    write->LiberaInstances = graph.CreateSRV(instances);
    write->LiberaExtra = graph.CreateSRV(extra ? extra : instances);
    write->LiberaExtraVectors = extra ? 4u : 0u;
    write->LiberaDrawnSlots = graph.CreateSRV(drawnSlots ? drawnSlots : CreateStructuredBuffer(graph,
        TEXT("LiberaGpu.NoDrawnSlots"), sizeof(uint32), 1, &kLbNoDrawnSlot, sizeof(kLbNoDrawnSlot)));
    write->LiberaSlotVector = drawnSlots ? 1u : 0u;
    if (parameters)
    {
        write->LiberaParameters = graph.CreateSRV(parameters);
        write->LiberaParameterVectors = uint32(step.ParameterOffsets.Num());
        write->LiberaFirstParameterVector = uint32(step.ParameterFirstChannel) / 4u;
    }
    FLiberaGpuModelSceneWriterCS::FPermutationDomain permutation;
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

bool ULiberaGpuEffectRuntime::WriteModelInstances(FSceneInterface* scene, FPrimitiveSceneDesc* primitive,
    const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection,
    float time)
{
    check(IsInGameThread());
    if (!State || !scene || !primitive || !primitive->GetSceneProxy() || !bIsPlaying ||
        !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.Kind == TEXT("RenderSprite"); }))
        return false;
    // #274: weak, so a stopped effect's state and particle buffers go at once; the scene runs the write when it next
    // updates GPU Scene (a scene that is not drawn keeps it pending), which must not keep them alive.
    auto weakState = TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe>(State);
    const auto primitiveInstances = GetStepInstanceCount(flowId);
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [weakState, flowId, cameraInverseView, cameraOrigin, cameraProjection, time, primitiveInstances](FRDGBuilder& graph,
            const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE)) return;
        // #335: a write without particles shows nothing, instead of the instances of an earlier frame.
        auto written = false;
        ON_SCOPE_EXIT { if (!written) AddLiberaGpuInstanceSceneHide(graph, params, primitiveInstances); };
        const auto state = weakState.Pin();
        if (!state) return;
        const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; });
        const auto count = state->Capacity;
        if (!step || count <= 0) return;
        // Write only from the particles of the current scope, not from a sealed or adopted buffer.
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.RendererInstances");
        const auto featureLevel = GMaxRHIFeatureLevel;
        const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
        const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
        const auto particleBase = consumer->Owner->DrawnBase(); // #278
        const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, *step, cameraProjection);
        const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, featureLevel, *state->ProfileName,
            particleBase);
        if (!outputs) return;
        const auto sprite = !step->bModel;
        const auto parts = sprite && step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1;
        const auto instanceCount = count * parts;
        auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(instanceCount) * 4u),
            sprite ? TEXT("LiberaGpu.SpriteInstances") : TEXT("LiberaGpu.ModelInstances"));
        FVector4f rows[6];
        LiberaGpuInstanceRows(render, sprite, rows);
        FRDGBufferRef extra = nullptr;
        auto sorted = false;
        const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, *step, render.View, sorted, nullptr,
            particleBase);
        if (sprite)
        {
            extra = AddLiberaGpuSpriteInstancesBuild(graph, state->SpriteBuffer(graph, *step), *step, particles, outputs, count,
                parts, rows, instances, order, sorted, false, nullptr, particleBase);
        }
        else
        {
            AddLiberaGpuModelInstancesBuild(graph, *step, particles, outputs, count, rows, instances, order, sorted, particleBase);
        }
        const auto parameters = AddLiberaGpuInstanceParameters(graph, *step, outputs, count, parts, false, order, sorted); // #300
        AddLiberaGpuInstanceSceneWrite(graph, params, instances, extra, instanceCount, state->HostOrigin, nullptr, parameters, *step);
        written = true;
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    return true;
}

FLiberaRenderTargetGpuSource ULiberaGpuEffectRuntime::GetRenderTargetSpriteSource(const FString& flowId) const
{
    check(IsInGameThread());
    if (!State || !bIsPlaying) return {};
    auto state = State.ToSharedRef();
    return [state, flowId](FRDGBuilder& graph, const FSceneView& view, FLiberaRenderTargetGpuInstances& output) -> bool
    {
        // Private selected verification draws through its own path; render targets use the shared particles.
        if (state->PrivateSelection.load()) return false;
        const auto* step = state->Flow.FindByPredicate([&](const auto& item)
            { return item.Id == flowId && item.Kind == TEXT("RenderSprite") && !item.bModel && !item.bMetaball && !item.bDecal; });
        const auto count = state->Capacity;
        if (!step || count <= 0) return false;
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return false;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.RenderTargetSprites");
        const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
        const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
        const auto particleBase = consumer->Owner->DrawnBase(); // #278
        // The Render Graph for this view's camera (a camera-facing quad faces every view it is drawn in).
        const auto render = state->RenderView(view, *step);
        const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, view.GetFeatureLevel(), *state->ProfileName,
            particleBase);
        if (!outputs) return false;
        const auto parts = step->bSpriteAnimation ? FMath::Max(step->SpritePartCount, 1) : 1;
        FVector4f rows[6];
        LiberaGpuInstanceRows(render, true, rows);
        const auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count * parts) * 4u),
            TEXT("LiberaGpu.RenderTargetSpriteInstances"));
        auto sorted = false;
        const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, *step, render.View, sorted, nullptr,
            particleBase);
        output.Custom = AddLiberaGpuSpriteInstancesBuild(graph, state->SpriteBuffer(graph, *step), *step, particles, outputs,
            count, parts, rows, instances, order, sorted, false, nullptr, particleBase);
        output.Instances = instances;
        output.Count = uint32(count * parts);
        output.CustomStride = 4;
        output.Capacity = uint32(count);
        output.Origin = state->HostOrigin;
        return true;
    };
}
