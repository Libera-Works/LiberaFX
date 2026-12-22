#include "LiberaGpuCpuSpriteBounds.h"
#include "LiberaGpuShaders.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

class FLiberaGpuInstanceReachCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuInstanceReachCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuInstanceReachCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuInstanceReach (gpu-instance-reach).
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuReachInstances)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuReachReach)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuReachOutputs)
        SHADER_PARAMETER(uint32, LiberaGpuReachInstanceCount)
        SHADER_PARAMETER(uint32, LiberaGpuReachOutputStride)
        SHADER_PARAMETER(uint32, LiberaGpuReachOffsetSlot)
        SHADER_PARAMETER(float, LiberaGpuReachUnits)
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

class FLiberaGpuInstanceReachWorldCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuInstanceReachWorldCS);
    using FParameters = FLiberaGpuInstanceReachCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuInstanceReachWorldCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return FLiberaGpuInstanceReachCS::ShouldCompilePermutation(parameters);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuInstanceReachWorldCS, "/LiberaGpu/Private/LiberaGpuInstanceReach.usf", "MeasureWorld", SF_Compute);

static constexpr uint32 kLbReachBytes = 2 * sizeof(uint32);

int32 FLiberaGpuCpuSpriteBounds::Update(FRDGBuilder& graph, FRDGBufferRef instances, uint32 count,
    const FLiberaGpuCpuSpriteFrame& frame, const FLiberaGpuFlowStep& step, FRDGBufferRef outputs)
{
    auto free = -1;
    for (auto slot = 0; slot < kLbSlots; ++slot)
    {
        if (bPending[slot] && Readbacks[slot].IsReady())
        {
            auto reach = -1.0; // no instance drawn: the tracker keeps what it has
            if (const auto* data = static_cast<const uint32*>(Readbacks[slot].Get().Lock(kLbReachBytes)))
            {
                // First 0: no instance drawn; else the bits of the reach + 1. Second: the bits of the longest World Offset.
                if (data[0] != 0) reach = double(FMath::AsFloat(data[0] - 1u)) + FMath::AsFloat(data[1]);
                Readbacks[slot].Get().Unlock();
            }
            bPending[slot] = false;
            FScopeLock guard(&Lock);
            Reach.add(reach);
        }
        if (!bPending[slot] && free < 0) free = slot;
    }
    if (free < 0 || !frame.Positions.valid || count == 0) return -1; // every download in flight: skip, never wait
    const auto reach = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 2), TEXT("LiberaGpu.CpuSpriteReach"));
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
    const auto measure = TShaderMapRef<FLiberaGpuInstanceReachCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    ClearUnusedGraphResources(measure, pass); // the outputs
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.CpuSpriteReach"), measure, pass,
        FIntVector(int32(FMath::DivideAndRoundUp(count, 64u)), 1, 1));
    const auto port = LiberaGpuStepPort(step, liberafx::draw::kLbWorldOffsetChannel);
    if (port != INDEX_NONE && outputs)
    {
        auto* world = graph.AllocParameters<FLiberaGpuInstanceReachCS::FParameters>();
        world->LiberaGpuReachReach = reachView;
        world->LiberaGpuReachOutputs = graph.CreateSRV(outputs);
        world->LiberaGpuReachInstanceCount = uint32(frame.Count);
        world->LiberaGpuReachOutputStride = uint32(step.RenderStride);
        world->LiberaGpuReachOffsetSlot = uint32(step.ParameterOffsets[port]);
        world->LiberaGpuReachUnits = LiberaGpuUnitsPerMetre(frame.EffectToHost);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.CpuSpriteWorldOffset"),
            TShaderMapRef<FLiberaGpuInstanceReachWorldCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), world,
            FIntVector(FMath::DivideAndRoundUp(frame.Count, 64), 1, 1));
    }
    Readbacks[free].Enqueue(graph, reach, kLbReachBytes, TEXT("LiberaGpu.CpuSpriteBoundsReadback"));
    bPending[free] = true;
    return free;
}
