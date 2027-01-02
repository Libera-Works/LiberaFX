#include "Gpu/LiberaGpuModelPlaces.h"
#include "GPUSceneWriter.h"
#include "GlobalShader.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneDesc.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "ShaderParameterStruct.h"

class FLiberaGpuModelRestCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelRestCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelRestCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, LiberaPrimitiveId)
        SHADER_PARAMETER(uint32, LiberaInstanceCount)
        SHADER_PARAMETER(uint32, LiberaPayloadDataFlags)
        SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, GPUSceneWriterParameters)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
#if UE_VERSION_OLDER_THAN(5, 9, 0)
        return UseGPUScene(parameters.Platform);
#else
        return true;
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
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuModelRestCS, "/LiberaGpu/Private/LiberaGpuModelRest.usf", "RestInstances", SF_Compute);

FLiberaGpuModelPlaces::~FLiberaGpuModelPlaces()
{
    if (Table) ENQUEUE_RENDER_COMMAND(LiberaGpuForgetModelPlaces)([table = MoveTemp(Table)](FRHICommandListImmediate&) {});
}

void FLiberaGpuModelPlaces::Rest(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 instances, uint64 frame)
{
    check(IsInGameThread());
    if (bAtRest || LastWrite >= frame || LastRun.load(std::memory_order_acquire) != LastWrite) return;
    if (!scene || !primitive || !primitive->GetSceneProxy() || instances <= 0) return;
    bAtRest = true;
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [instances](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE)) return;
        auto* rest = graph.AllocParameters<FLiberaGpuModelRestCS::FParameters>();
        rest->LiberaPrimitiveId = params.PersistentPrimitiveId;
        rest->LiberaInstanceCount = uint32(instances);
        rest->LiberaPayloadDataFlags = params.PackedInstanceSceneDataFlags;
        rest->GPUSceneWriterParameters = params.GPUWriteParams;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Rest"),
            ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, TShaderMapRef<FLiberaGpuModelRestCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)),
            rest, FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(instances, 64)));
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

FLiberaGpuModelPlaces::FTables FLiberaGpuModelPlaces::Begin(FRDGBuilder& graph, int32 rows, const FVector& origin, uint64 frame)
{
    check(IsInRenderingThread());
    auto tables = FTables{};
    if (Table && LastRun.load(std::memory_order_relaxed) + 1 == frame)
    {
        tables.Before = graph.RegisterExternalBuffer(Table);
        tables.BeforeRows = Rows;
        tables.BeforeOrigin = Origin;
    }
    tables.Now = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(FMath::Max(rows, 1)) * kLbRows), TEXT("LiberaGpu.ModelPlaces"));
    AddClearUAVPass(graph, graph.CreateUAV(tables.Now), 0u); // a slot without a particle has no place
    graph.QueueBufferExtraction(tables.Now, &Table);
    Rows = rows;
    Origin = origin;
    LastRun.store(frame, std::memory_order_release);
    return tables;
}
