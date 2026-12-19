#include "LiberaGpuCpuSpriteBounds.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

class FLiberaGpuInstanceReachCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuInstanceReachCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuInstanceReachCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Runtime/Shared/Shaders/GpuInstanceReach (gpu-instance-reach).
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuReachInstances)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuReachReach)
        SHADER_PARAMETER(uint32, LiberaGpuReachInstanceCount)
        SHADER_PARAMETER(FVector4f, LiberaGpuReachBoxMin)
        SHADER_PARAMETER(FVector4f, LiberaGpuReachBoxMax)
        SHADER_PARAMETER(FVector4f, LiberaGpuReachMeshCentre)
        SHADER_PARAMETER(FVector4f, LiberaGpuReachMeshExtent)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuInstanceReachCS, "/LiberaGpu/Private/LiberaGpuInstanceReach.usf", "Measure", SF_Compute);

int32 FLiberaGpuCpuSpriteBounds::Update(FRDGBuilder& graph, FRDGBufferRef instances, uint32 count,
    const FLiberaGpuCpuSpriteFrame& frame)
{
    auto free = -1;
    for (auto slot = 0; slot < kLbSlots; ++slot)
    {
        if (bPending[slot] && Readbacks[slot].IsReady())
        {
            auto reach = -1.0; // no instance drawn: the tracker keeps what it has
            if (const auto* data = static_cast<const uint32*>(Readbacks[slot].Get().Lock(sizeof(uint32))))
            {
                // 0: no instance drawn; else the bits of the reach + 1.
                if (*data != 0) reach = FMath::AsFloat(*data - 1u);
                Readbacks[slot].Get().Unlock();
            }
            bPending[slot] = false;
            FScopeLock guard(&Lock);
            Reach.add(reach);
        }
        if (!bPending[slot] && free < 0) free = slot;
    }
    if (free < 0 || !frame.Positions.valid || count == 0) return -1; // every download in flight: skip, never wait
    const auto reach = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("LiberaGpu.CpuSpriteReach"));
    const auto reachView = graph.CreateUAV(reach);
    AddClearUAVPass(graph, reachView, 0u);
    auto* pass = graph.AllocParameters<FLiberaGpuInstanceReachCS::FParameters>();
    pass->LiberaGpuReachInstances = graph.CreateUAV(instances);
    pass->LiberaGpuReachReach = reachView;
    pass->LiberaGpuReachInstanceCount = count;
    pass->LiberaGpuReachBoxMin = FVector4f(frame.Positions.min[0], frame.Positions.min[1], frame.Positions.min[2], 0);
    pass->LiberaGpuReachBoxMax = FVector4f(frame.Positions.max[0], frame.Positions.max[1], frame.Positions.max[2], 0);
    pass->LiberaGpuReachMeshCentre = FVector4f(FVector3f(frame.MeshCentre), 0);
    pass->LiberaGpuReachMeshExtent = FVector4f(FVector3f(frame.MeshExtent), 0);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.CpuSpriteReach"),
        TShaderMapRef<FLiberaGpuInstanceReachCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), pass,
        FIntVector(int32(FMath::DivideAndRoundUp(count, 64u)), 1, 1));
    Readbacks[free].Enqueue(graph, reach, sizeof(uint32), TEXT("LiberaGpu.CpuSpriteBoundsReadback"));
    bPending[free] = true;
    return free;
}
