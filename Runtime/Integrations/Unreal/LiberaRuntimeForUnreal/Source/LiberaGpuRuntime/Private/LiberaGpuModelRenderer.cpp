// GPU Model Renderer (docs/design/gpu-particles.md): an engine model at each live GPU particle, drawn
// with engine instancing and the model's own materials. Per frame, in the GPU Scene update:
//   1. the step's Render Graph runs for the player camera (LiberaGpuRenderGraph.usf);
//   2. LiberaGpuModelInstances.usf (shader SDK) turns its outputs into host instance rows and colour;
//   3. LiberaGpuModelSceneWriter.usf writes them into the ISM primitive's GPU Scene instances
//      (the FScene::UpdatePrimitiveInstancesFromCompute pattern of Engine/Plugins/PCG).
#include "LiberaGpuState.h"
#include "GPUSceneWriter.h"
#include "PrimitiveSceneDesc.h"
#include "SceneInterface.h"

class FLiberaGpuModelInstancesCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelInstancesCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelInstancesCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Runtime/Shared/Shaders/GpuModelInstances (gpu-model-instances).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaModelParticle>, LiberaGpuModelParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuModelOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuModelInstances)
        SHADER_PARAMETER(uint32, LiberaGpuModelCapacity)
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

class FLiberaGpuModelSceneWriterCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelSceneWriterCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelSceneWriterCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, LiberaPrimitiveId)
        SHADER_PARAMETER(uint32, LiberaInstanceCount)
        SHADER_PARAMETER(uint32, LiberaCustomDataCount)
        SHADER_PARAMETER(uint32, LiberaPayloadDataFlags)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaInstances)
        SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, GPUSceneWriterParameters)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return UseGPUScene(parameters.Platform, GetMaxSupportedFeatureLevel(parameters.Platform));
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

TArray<FString> ULiberaGpuEffectRuntime::GetModelSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bModel) steps.Add(step.Id);
    return steps;
}

int32 ULiberaGpuEffectRuntime::GetParticleCapacity() const
{
    return State ? State->Capacity : 0;
}

bool ULiberaGpuEffectRuntime::WriteModelInstances(FSceneInterface* scene, FPrimitiveSceneDesc* primitive,
    const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, float time)
{
    check(IsInGameThread());
    if (!State || !scene || !primitive || !primitive->GetSceneProxy() || !bIsPlaying ||
        !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.bModel; }))
        return false;
    auto state = State.ToSharedRef();
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [state, flowId, cameraInverseView, cameraOrigin, time](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; });
        const auto count = state->Capacity;
        if (!step || count <= 0 || params.PersistentPrimitiveId == uint32(INDEX_NONE) ||
            params.InstanceSceneDataOffset == uint32(INDEX_NONE))
            return;
        // Write only from the particles of the current scope; a sealed or adopted buffer keeps last frame's instances.
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->Owner->Particles) return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.ModelInstances");
        const auto featureLevel = GMaxRHIFeatureLevel;
        const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->Particles));
        const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, *step);
        const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, count, render, featureLevel, *state->ProfileName);
        if (!outputs) return;
        auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * 4u),
            TEXT("LiberaGpu.ModelInstances"));
        auto build = graph.AllocParameters<FLiberaGpuModelInstancesCS::FParameters>();
        build->LiberaGpuModelParticles = particles;
        build->LiberaGpuModelOutputs = graph.CreateSRV(outputs);
        build->LiberaGpuModelInstances = graph.CreateUAV(instances);
        build->LiberaGpuModelCapacity = uint32(count);
        build->LiberaGpuModelOutputStride = uint32(step->RenderStride);
        build->LiberaGpuModelSlots = FUintVector4(step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot,
            step->RenderZAxisSlot);
        build->LiberaGpuModelMoreSlots = FUintVector4(step->RenderScaleSlot, step->RenderColorSlot, 0, 0);
        // Effect world to host world; host model space to effect model space (the basis inverse, units
        // included), so the model keeps its host size: the CPU Model Renderer's conjugation.
        const auto& host = render.EffectToHost;
        const auto inverse = host.Inverse();
        for (auto row = 0; row < 3; ++row)
        {
            build->LiberaGpuModelRows[row] = FVector4f(host.M[row][0], host.M[row][1], host.M[row][2], host.M[row][3]);
            build->LiberaGpuModelRows[row + 3] = FVector4f(inverse.M[row][0], inverse.M[row][1], inverse.M[row][2], 0);
        }
        auto shaderMap = GetGlobalShaderMap(featureLevel);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Build"),
            TShaderMapRef<FLiberaGpuModelInstancesCS>(shaderMap), build, FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1));
        auto write = graph.AllocParameters<FLiberaGpuModelSceneWriterCS::FParameters>();
        write->LiberaPrimitiveId = params.PersistentPrimitiveId;
        write->LiberaInstanceCount = uint32(count);
        write->LiberaCustomDataCount = params.NumCustomDataFloats;
        write->LiberaPayloadDataFlags = params.PackedInstanceSceneDataFlags;
        write->LiberaInstances = graph.CreateSRV(instances);
        PRAGMA_DISABLE_DEPRECATION_WARNINGS
        write->GPUSceneWriterParameters = params.GPUWriteParams;
        PRAGMA_ENABLE_DEPRECATION_WARNINGS
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Write"),
            ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, TShaderMapRef<FLiberaGpuModelSceneWriterCS>(shaderMap), write,
            FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(count, 64)));
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    return true;
}
