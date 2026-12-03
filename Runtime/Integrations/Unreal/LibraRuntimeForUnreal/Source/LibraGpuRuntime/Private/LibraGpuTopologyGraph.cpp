#include "LibraGpuTopologyGraph.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

namespace
{
    class FLibraGpuTopologySpatialCS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FLibraGpuTopologySpatialCS);
        SHADER_USE_PARAMETER_STRUCT(FLibraGpuTopologySpatialCS, FGlobalShader);
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Particles)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FUintVector2>, Edges)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint32>, EdgeCount)
            SHADER_PARAMETER(uint32, Capacity)
            SHADER_PARAMETER(uint32, MaxEdges)
            SHADER_PARAMETER(uint32, MaxNeighbors)
            SHADER_PARAMETER(float, SearchRadius)
        END_SHADER_PARAMETER_STRUCT()
    };

    class FLibraGpuTopologyShortestPathInitCS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FLibraGpuTopologyShortestPathInitCS);
        SHADER_USE_PARAMETER_STRUCT(FLibraGpuTopologyShortestPathInitCS, FGlobalShader);
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Particles)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint32>, Distances)
            SHADER_PARAMETER(uint32, Capacity)
            SHADER_PARAMETER(uint32, SourceIndex)
        END_SHADER_PARAMETER_STRUCT()
    };

    class FLibraGpuTopologyShortestPathCS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FLibraGpuTopologyShortestPathCS);
        SHADER_USE_PARAMETER_STRUCT(FLibraGpuTopologyShortestPathCS, FGlobalShader);
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FUintVector2>, Edges)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint32>, EdgeCount)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint32>, Distances)
            SHADER_PARAMETER(uint32, Capacity)
            SHADER_PARAMETER(uint32, MaxEdges)
        END_SHADER_PARAMETER_STRUCT()
    };

    class FLibraGpuTopologyNeighborPropCS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FLibraGpuTopologyNeighborPropCS);
        SHADER_USE_PARAMETER_STRUCT(FLibraGpuTopologyNeighborPropCS, FGlobalShader);
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Particles)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FUintVector2>, Edges)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint32>, EdgeCount)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, ScalarIn)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, ScalarOut)
            SHADER_PARAMETER(uint32, Capacity)
            SHADER_PARAMETER(uint32, MaxEdges)
            SHADER_PARAMETER(float, BlendWeight)
        END_SHADER_PARAMETER_STRUCT()
    };
}

IMPLEMENT_GLOBAL_SHADER(FLibraGpuTopologySpatialCS, "/LibraGpu/Private/LibraGpuTopologyGraph.usf", "LibraGpuTopologySpatialCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTopologyShortestPathInitCS, "/LibraGpu/Private/LibraGpuTopologyGraph.usf", "LibraGpuTopologyShortestPathInitCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTopologyShortestPathCS, "/LibraGpu/Private/LibraGpuTopologyGraph.usf", "LibraGpuTopologyShortestPathCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTopologyNeighborPropCS, "/LibraGpu/Private/LibraGpuTopologyGraph.usf", "LibraGpuTopologyNeighborPropCS", SF_Compute);

namespace LibraGpuPrivate
{
    void DispatchTopologyGraphPlan(
        FRDGBuilder& Graph,
        const FLibraGpuTopologyGraphPlan& Plan,
        FRDGBufferSRV* ParticlesSRV,
        uint32 Capacity,
        FLibraGpuTopologyGraphOutputs& OutOutputs)
    {
        if (!Plan.bValid || !ParticlesSRV || Capacity == 0 || Plan.Passes.IsEmpty())
        {
            return;
        }

        const uint32 MaxEdges = FMath::Max(1u, Plan.TotalEstimatedSegments);
        OutOutputs.Edges = Graph.CreateBuffer(
            FRDGBufferDesc::CreateStructuredDesc(8, MaxEdges), TEXT("LibraGpu.TopologyGraph.Edges"));
        OutOutputs.EdgeCount = Graph.CreateBuffer(
            FRDGBufferDesc::CreateStructuredDesc(4, 1), TEXT("LibraGpu.TopologyGraph.EdgeCount"));
        OutOutputs.Distances = Graph.CreateBuffer(
            FRDGBufferDesc::CreateStructuredDesc(4, Capacity), TEXT("LibraGpu.TopologyGraph.Distances"));
        OutOutputs.PropagatedScalars = Graph.CreateBuffer(
            FRDGBufferDesc::CreateStructuredDesc(4, Capacity), TEXT("LibraGpu.TopologyGraph.Propagated"));

        AddClearUAVPass(Graph, Graph.CreateUAV(OutOutputs.EdgeCount), 0u);
        AddClearUAVPass(Graph, Graph.CreateUAV(OutOutputs.PropagatedScalars), 0u);

        const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
        const uint32 ParticleGroups = FMath::DivideAndRoundUp(Capacity, 64u);
        auto* EdgesUAV = Graph.CreateUAV(OutOutputs.Edges);
        auto* EdgeCountUAV = Graph.CreateUAV(OutOutputs.EdgeCount);
        auto* DistancesUAV = Graph.CreateUAV(OutOutputs.Distances);

        for (const FLibraGpuTopologyPassPlan& Pass : Plan.Passes)
        {
            if (Pass.Kind == 3) // Spatial
            {
                auto* Params = Graph.AllocParameters<FLibraGpuTopologySpatialCS::FParameters>();
                Params->Particles = ParticlesSRV;
                Params->Edges = EdgesUAV;
                Params->EdgeCount = EdgeCountUAV;
                Params->Capacity = Capacity;
                Params->MaxEdges = MaxEdges;
                Params->MaxNeighbors = FMath::Max(1u, Pass.EstimatedSegmentCapacity / FMath::Max(1u, Capacity));
                Params->SearchRadius = 2.0f;
                TShaderMapRef<FLibraGpuTopologySpatialCS> Shader(ShaderMap);
                FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("LibraGpu.TopologySpatial"),
                    Shader, Params, FIntVector(FMath::Max(1u, Pass.DispatchGroupsX), 1, 1));
            }
            else if (Pass.Kind == 6) // ShortestPath
            {
                auto* InitParams = Graph.AllocParameters<FLibraGpuTopologyShortestPathInitCS::FParameters>();
                InitParams->Particles = ParticlesSRV;
                InitParams->Distances = DistancesUAV;
                InitParams->Capacity = Capacity;
                InitParams->SourceIndex = 0u;
                TShaderMapRef<FLibraGpuTopologyShortestPathInitCS> InitShader(ShaderMap);
                FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("LibraGpu.TopologyShortestPathInit"),
                    InitShader, InitParams, FIntVector(ParticleGroups, 1, 1));

                const uint32 EdgeGroups = FMath::DivideAndRoundUp(MaxEdges, 64u);
                TShaderMapRef<FLibraGpuTopologyShortestPathCS> RelaxShader(ShaderMap);
                for (uint32 Hop = 0; Hop < 8u; ++Hop)
                {
                    auto* RelaxParams = Graph.AllocParameters<FLibraGpuTopologyShortestPathCS::FParameters>();
                    RelaxParams->Edges = EdgesUAV;
                    RelaxParams->EdgeCount = EdgeCountUAV;
                    RelaxParams->Distances = DistancesUAV;
                    RelaxParams->Capacity = Capacity;
                    RelaxParams->MaxEdges = MaxEdges;
                    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("LibraGpu.TopologyShortestPathRelax"),
                        RelaxShader, RelaxParams, FIntVector(EdgeGroups, 1, 1));
                }
            }
            else if (Pass.Kind == 7) // NeighborPropagation
            {
                FRDGBufferRef ScratchIn = Graph.CreateBuffer(
                    FRDGBufferDesc::CreateStructuredDesc(4, Capacity), TEXT("LibraGpu.TopologyGraph.ScalarIn"));
                AddCopyBufferPass(Graph, ScratchIn, OutOutputs.Distances);
                auto* PropParams = Graph.AllocParameters<FLibraGpuTopologyNeighborPropCS::FParameters>();
                PropParams->Particles = ParticlesSRV;
                PropParams->Edges = EdgesUAV;
                PropParams->EdgeCount = EdgeCountUAV;
                PropParams->ScalarIn = Graph.CreateSRV(ScratchIn);
                PropParams->ScalarOut = Graph.CreateUAV(OutOutputs.PropagatedScalars);
                PropParams->Capacity = Capacity;
                PropParams->MaxEdges = MaxEdges;
                PropParams->BlendWeight = 0.5f;
                TShaderMapRef<FLibraGpuTopologyNeighborPropCS> PropShader(ShaderMap);
                FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("LibraGpu.TopologyNeighborProp"),
                    PropShader, PropParams, FIntVector(FMath::Max(1u, Pass.DispatchGroupsX), 1, 1));
            }
        }
    }
}
