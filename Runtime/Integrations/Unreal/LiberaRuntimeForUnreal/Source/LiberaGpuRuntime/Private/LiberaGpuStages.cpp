#include "LiberaGpuStages.h"

void LiberaGpuCountStages(uint64 systems); // LiberaGpuParticleDispatch.cpp

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuStageResults, )
    RDG_BUFFER_ACCESS_ARRAY(Buffers)
END_SHADER_PARAMETER_STRUCT()

void FLiberaGpuStages::Flush(FRDGBuilder& graph)
{
    static const TCHAR* const kLbNames[] = {TEXT("RenderGraph"), TEXT("Sort"), TEXT("SpriteInstances"), TEXT("ModelInstances"),
        TEXT("InstanceParameters")};
    for (auto& stage : Stages) stage.Value->AddPasses(graph, kLbNames[stage.Key >> 16]);
    Stages.Reset();
    if (Systems > 1) LiberaGpuCountStages(uint64(Systems));
    Systems = 0;
    Instances = 0;
    if (Results.IsEmpty()) return;
    auto* results = graph.AllocParameters<FLiberaGpuStageResults>();
    for (auto* buffer : Results) results->Buffers.Emplace(buffer, ERHIAccess::SRVCompute);
    Results.Reset();
    graph.AddPass(RDG_EVENT_NAME("LiberaGpu.StageResults"), results, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
        [](FRDGAsyncTask, FRHIComputeCommandList&) {});
}
