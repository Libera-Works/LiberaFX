// GPU constraint solver (#108, #193): the RDG passes of LiberaGpuConstraint.usf (Core reads metadata.constraints).
#include "LiberaGpuConstraints.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuTopology.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuConstraintParameters, )
    // Generated from Runtime/Shared/Shaders/GpuConstraint (gpu-constraint@3). Every kernel binds the whole set, in the
    // module's order.
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaParticle>, LiberaGpuConstraintParticles)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuConstraintCustomData)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuConstraintPositions)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuConstraintLinks)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaGpuConstraintTopologyPoints)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuConstraintTopologySegments)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuConstraintTopologyCounters)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaParticle>, LiberaGpuConstraintEvents)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintCapacity)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintSpawnTotal)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintCustomStride)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintIdOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintPrevOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintRestOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintInvMassOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintLinkOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintRestScaleOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintTensionOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintPass)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintIterations)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintSubsteps)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintLinkClass)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintSegmentCapacity)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintPointCapacity)
    SHADER_PARAMETER(float, LiberaGpuConstraintDeltaTime)
    SHADER_PARAMETER(float, LiberaGpuConstraintSubstepTime)
    SHADER_PARAMETER(float, LiberaGpuConstraintCompliance)
    SHADER_PARAMETER(float, LiberaGpuConstraintBendCompliance)
    SHADER_PARAMETER(float, LiberaGpuConstraintDamping)
    SHADER_PARAMETER(float, LiberaGpuConstraintBreakStretch)
    SHADER_PARAMETER(float, LiberaGpuConstraintRelaxation)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintShapeCount)
    SHADER_PARAMETER(float, LiberaGpuConstraintCollideRadius)
    SHADER_PARAMETER(float, LiberaGpuConstraintCollideFriction)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintBreakEvents)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved1)
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_GPU_CONSTRAINT_KERNEL(ClassName, Entry) \
    class ClassName : public FGlobalShader \
    { \
    public: \
        using FParameters = FLiberaGpuConstraintParameters; \
        DECLARE_GLOBAL_SHADER(ClassName); \
        SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
        { \
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
        } \
    }; \
    IMPLEMENT_GLOBAL_SHADER(ClassName, "/LiberaGpu/Private/LiberaGpuConstraint.usf", Entry, SF_Compute)

LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintBeginCS, "Begin");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintSolveCS, "Solve");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintFinishCS, "Finish");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintResetCS, "Reset");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintGatherCS, "Gather");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintLinkCS, "Link");
#undef LIBERA_GPU_CONSTRAINT_KERNEL

uint32 LiberaGpuConstraintSpawnTotal(uint32 previousTotal, uint32 spawnStart, uint32 spawnCount, uint32 capacity)
{
    if (capacity == 0) return previousTotal;
    auto total = previousTotal + spawnCount;
    const auto cursor = (spawnStart % capacity + spawnCount) % capacity;
    if (total % capacity != cursor) total += (cursor + capacity - total % capacity) % capacity;
    return total;
}

FLiberaGpuConstraintBuffers CreateLiberaGpuConstraintBuffers(FRDGBuilder& graph, const FLiberaGpuConstraints& constraints,
    TRefCountPtr<FRDGPooledBuffer>& links, uint32 capacity)
{
    auto buffers = FLiberaGpuConstraintBuffers{};
    buffers.Scratch = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), FMath::Max(5u * capacity, 5u)),
        TEXT("LiberaGpu.ConstraintPositions"));
    // GpuConstraints.LinkHeaderWords + LinkWordsPerParticle x capacity, zero at creation (no links yet).
    const auto words = 4u + 9u * capacity;
    if (links && links->Desc.NumElements == words && links->Desc.BytesPerElement == 4)
        buffers.Links = graph.RegisterExternalBuffer(links);
    else
    {
        buffers.Links = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, words), TEXT("LiberaGpu.ConstraintLinks"));
        AddClearUAVPass(graph, graph.CreateUAV(buffers.Links), 0u);
        links = graph.ConvertToExternalBuffer(buffers.Links);
    }
    buffers.EmptyPoints = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1), TEXT("LiberaGpu.ConstraintNoPoints"));
    AddClearUAVPass(graph, graph.CreateUAV(buffers.EmptyPoints), 0u);
    buffers.EmptyWords = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 2), TEXT("LiberaGpu.ConstraintNoSegments"));
    AddClearUAVPass(graph, graph.CreateUAV(buffers.EmptyWords), 0u);
    if (constraints.Shapes.Num() > 0)
        buffers.Shapes = CreateStructuredBuffer(graph, TEXT("LiberaGpu.ConstraintShapes"), constraints.Shapes);
    return buffers;
}

static FLiberaGpuConstraintParameters* ConstraintParameters(FRDGBuilder& graph, const FLiberaGpuConstraints& c, FRDGBufferRef particles,
    FRDGBufferRef customData, const FLiberaGpuConstraintBuffers& buffers, uint32 capacity, uint32 customStride, uint32 spawnTotal,
    float deltaTime, uint32 pass)
{
    auto parameters = graph.AllocParameters<FLiberaGpuConstraintParameters>();
    parameters->LiberaGpuConstraintParticles = graph.CreateUAV(particles);
    parameters->LiberaGpuConstraintCustomData = graph.CreateUAV(customData);
    parameters->LiberaGpuConstraintPositions = graph.CreateUAV(buffers.Scratch);
    parameters->LiberaGpuConstraintLinks = graph.CreateUAV(buffers.Links);
    parameters->LiberaGpuConstraintTopologyPoints = graph.CreateSRV(buffers.EmptyPoints);
    parameters->LiberaGpuConstraintTopologySegments = graph.CreateSRV(buffers.EmptyWords);
    parameters->LiberaGpuConstraintTopologyCounters = graph.CreateSRV(buffers.EmptyWords);
    parameters->LiberaGpuConstraintEvents = graph.CreateUAV(buffers.Events);
    parameters->LiberaGpuConstraintCapacity = capacity;
    parameters->LiberaGpuConstraintSpawnTotal = spawnTotal;
    parameters->LiberaGpuConstraintCustomStride = customStride;
    parameters->LiberaGpuConstraintIdOffset = c.IdOffset;
    parameters->LiberaGpuConstraintPrevOffset = c.PrevOffset;
    parameters->LiberaGpuConstraintRestOffset = c.RestOffset;
    parameters->LiberaGpuConstraintInvMassOffset = c.InvMassOffset;
    parameters->LiberaGpuConstraintLinkOffset = c.LinkOffset;
    parameters->LiberaGpuConstraintRestScaleOffset = c.RestScaleOffset;
    parameters->LiberaGpuConstraintTensionOffset = c.TensionOffset;
    parameters->LiberaGpuConstraintPass = pass;
    parameters->LiberaGpuConstraintIterations = c.Iterations;
    parameters->LiberaGpuConstraintSubsteps = c.Substeps;
    parameters->LiberaGpuConstraintLinkClass = 0;
    parameters->LiberaGpuConstraintSegmentCapacity = 0;
    parameters->LiberaGpuConstraintPointCapacity = 0;
    parameters->LiberaGpuConstraintDeltaTime = deltaTime;
    parameters->LiberaGpuConstraintSubstepTime = c.Substeps ? deltaTime / float(c.Substeps) : deltaTime;
    parameters->LiberaGpuConstraintCompliance = c.Compliance;
    parameters->LiberaGpuConstraintBendCompliance = c.BendCompliance;
    parameters->LiberaGpuConstraintDamping = c.Damping;
    parameters->LiberaGpuConstraintBreakStretch = c.BreakStretch;
    parameters->LiberaGpuConstraintRelaxation = 1.5f; // GpuConstraints.Relaxation
    parameters->LiberaGpuConstraintShapeCount = uint32(c.Shapes.Num() / 2);
    parameters->LiberaGpuConstraintCollideRadius = c.CollideRadius;
    parameters->LiberaGpuConstraintCollideFriction = c.CollideFriction;
    parameters->LiberaGpuConstraintBreakEvents = buffers.BreakEvents;
    parameters->LiberaGpuConstraintReserved1 = 0;
    return parameters;
}

void AddLiberaGpuConstraintBeginPass(FRDGBuilder& graph, const FLiberaGpuConstraints& constraints, FRDGBufferRef particles,
    FRDGBufferRef customData, const FLiberaGpuConstraintBuffers& buffers, uint32 capacity, uint32 customStride, uint32 spawnTotal,
    const TCHAR* profileName)
{
    if (!constraints.bEnabled || capacity == 0 || customStride == 0) return;
    TShaderMapRef<FLiberaGpuConstraintBeginCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintBegin", profileName), shader,
        ConstraintParameters(graph, constraints, particles, customData, buffers, capacity, customStride, spawnTotal, 0, 0),
        FIntVector(int32(FMath::DivideAndRoundUp(capacity, 64u)), 1, 1));
}

void AddLiberaGpuConstraintSolvePasses(FRDGBuilder& graph, const FLiberaGpuConstraints& constraints, FRDGBufferRef particles,
    FRDGBufferRef customData, const FLiberaGpuConstraintBuffers& buffers, uint32 capacity, uint32 customStride, uint32 spawnTotal,
    float deltaTime, const TCHAR* profileName)
{
    const auto passes = constraints.Passes();
    if (passes == 0 || capacity == 0 || customStride == 0) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Constraints");
    const auto groups = FIntVector(int32(FMath::DivideAndRoundUp(capacity, 64u)), 1, 1);
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    TShaderMapRef<FLiberaGpuConstraintSolveCS> solve(shaderMap);
    for (auto pass = 0u; pass < passes; ++pass)
    {
        auto parameters = ConstraintParameters(graph, constraints, particles, customData, buffers, capacity, customStride, spawnTotal, deltaTime, pass);
        if (buffers.Shapes) parameters->LiberaGpuConstraintTopologyPoints = graph.CreateSRV(buffers.Shapes);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintSolve.%u", profileName, pass), solve, parameters, groups);
    }
    TShaderMapRef<FLiberaGpuConstraintFinishCS> finish(shaderMap);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintFinish", profileName), finish,
        ConstraintParameters(graph, constraints, particles, customData, buffers, capacity, customStride, spawnTotal, deltaTime, passes),
        groups);
}

void AddLiberaGpuConstraintLinkPasses(FRDGBuilder& graph, const FLiberaGpuConstraints& constraints, FRDGBufferRef particles,
    FRDGBufferRef customData, const FLiberaGpuConstraintBuffers& buffers, const TArray<FLiberaGpuTopology>& topologies,
    uint32 capacity, uint32 customStride, uint32 spawnTotal, const TCHAR* profileName)
{
    if (!constraints.bEnabled || capacity == 0 || customStride == 0) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.ConstraintLinks");
    const auto groups = FIntVector(int32(FMath::DivideAndRoundUp(capacity, 64u)), 1, 1);
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintReset", profileName), TShaderMapRef<FLiberaGpuConstraintResetCS>(shaderMap),
        ConstraintParameters(graph, constraints, particles, customData, buffers, capacity, customStride, spawnTotal, 0, 0), groups);
    for (const auto& topology : topologies)
    {
        if (topology.Draw.Links == 0 || !topology.bBuilt || !topology.Points || !topology.Segments || !topology.Counters) continue;
        // The build's capacities, never an RDG/pool size (which rounds up).
        const auto pointCapacity = topology.Points->Desc.NumElements / 3;
        const auto segmentCapacity = topology.Segments->Desc.NumElements;
        auto parameters = ConstraintParameters(graph, constraints, particles, customData, buffers, capacity, customStride, spawnTotal, 0, 0);
        parameters->LiberaGpuConstraintTopologyPoints = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Points));
        parameters->LiberaGpuConstraintTopologySegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
        parameters->LiberaGpuConstraintTopologyCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
        parameters->LiberaGpuConstraintLinkClass = topology.Draw.Links == 2 ? 1u : 0u;
        parameters->LiberaGpuConstraintSegmentCapacity = segmentCapacity;
        parameters->LiberaGpuConstraintPointCapacity = pointCapacity;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintGather", profileName), TShaderMapRef<FLiberaGpuConstraintGatherCS>(shaderMap),
            parameters, FIntVector(int32(FMath::DivideAndRoundUp(FMath::Max(segmentCapacity, 1u), 64u)), 1, 1));
    }
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintLink", profileName), TShaderMapRef<FLiberaGpuConstraintLinkCS>(shaderMap),
        ConstraintParameters(graph, constraints, particles, customData, buffers, capacity, customStride, spawnTotal, 0, 0), groups);
}
