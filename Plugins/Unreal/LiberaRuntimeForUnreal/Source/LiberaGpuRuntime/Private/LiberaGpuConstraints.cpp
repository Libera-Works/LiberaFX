// GPU constraint solver (#108, #193, #469): the RDG passes of LiberaGpuConstraint.usf (Core reads metadata.constraints).
#include "LiberaGpuConstraints.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuTopology.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuConstraintParameters, )
    // Generated from Core/Shared/Shaders/GpuConstraint (gpu-constraint@4). Every kernel binds the whole set, in the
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
    SHADER_PARAMETER(uint32, LiberaGpuConstraintFirstNew)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintFurther)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved1)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved2)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved3)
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

FLiberaGpuConstraintBuffers CreateLiberaGpuConstraintBuffers(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints,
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
    for (const auto& constraint : constraints)
        buffers.Shapes.Add(constraint.Shapes.IsEmpty() ? nullptr
            : CreateStructuredBuffer(graph, TEXT("LiberaGpu.ConstraintShapes"), constraint.Shapes));
    return buffers;
}

// deltaTime: the step's for Solve and Finish, 0 for the kernels that do not solve.
static FLiberaGpuConstraintParameters* ConstraintParameters(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step, float deltaTime, uint32 pass)
{
    const auto& c = constraints[index];
    auto parameters = graph.AllocParameters<FLiberaGpuConstraintParameters>();
    parameters->LiberaGpuConstraintParticles = graph.CreateUAV(step.Particles);
    parameters->LiberaGpuConstraintCustomData = graph.CreateUAV(step.CustomData);
    parameters->LiberaGpuConstraintPositions = graph.CreateUAV(buffers.Scratch);
    parameters->LiberaGpuConstraintLinks = graph.CreateUAV(buffers.Links);
    parameters->LiberaGpuConstraintTopologyPoints = graph.CreateSRV(buffers.EmptyPoints);
    parameters->LiberaGpuConstraintTopologySegments = graph.CreateSRV(buffers.EmptyWords);
    parameters->LiberaGpuConstraintTopologyCounters = graph.CreateSRV(buffers.EmptyWords);
    parameters->LiberaGpuConstraintEvents = graph.CreateUAV(buffers.Events);
    parameters->LiberaGpuConstraintCapacity = step.Capacity;
    parameters->LiberaGpuConstraintSpawnTotal = step.SpawnTotal;
    parameters->LiberaGpuConstraintCustomStride = step.CustomStride;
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
    parameters->LiberaGpuConstraintFirstNew = step.SpawnTotal - step.SpawnCount + 1u;
    parameters->LiberaGpuConstraintFurther = uint32(index);
    parameters->LiberaGpuConstraintReserved1 = 0;
    parameters->LiberaGpuConstraintReserved2 = 0;
    parameters->LiberaGpuConstraintReserved3 = 0;
    return parameters;
}

void AddLiberaGpuConstraintBeginPass(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
{
    if (constraints.IsEmpty() || !step.Runs()) return;
    TShaderMapRef<FLiberaGpuConstraintBeginCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintBegin", step.ProfileName), shader,
        ConstraintParameters(graph, constraints, 0, buffers, step, 0, 0), FIntVector(int32(FMath::DivideAndRoundUp(step.Capacity, 64u)), 1, 1));
}

void AddLiberaGpuConstraintSolvePasses(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
{
    const auto passes = constraints[index].Passes();
    if (passes == 0 || !step.Runs()) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Constraints");
    const auto groups = FIntVector(int32(FMath::DivideAndRoundUp(step.Capacity, 64u)), 1, 1);
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    TShaderMapRef<FLiberaGpuConstraintSolveCS> solve(shaderMap);
    for (auto pass = 0u; pass < passes; ++pass)
    {
        auto parameters = ConstraintParameters(graph, constraints, index, buffers, step, step.DeltaTime, pass);
        if (buffers.Shapes[index]) parameters->LiberaGpuConstraintTopologyPoints = graph.CreateSRV(buffers.Shapes[index]);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintSolve.%d.%u", step.ProfileName, index, pass), solve, parameters, groups);
    }
    TShaderMapRef<FLiberaGpuConstraintFinishCS> finish(shaderMap);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintFinish.%d", step.ProfileName, index), finish,
        ConstraintParameters(graph, constraints, index, buffers, step, step.DeltaTime, passes), groups);
}

void AddLiberaGpuConstraintLinkPasses(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step, const TArray<FLiberaGpuTopology>& topologies)
{
    if (!step.Runs()) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.ConstraintLinks");
    const auto groups = FIntVector(int32(FMath::DivideAndRoundUp(step.Capacity, 64u)), 1, 1);
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintReset.%d", step.ProfileName, index),
        TShaderMapRef<FLiberaGpuConstraintResetCS>(shaderMap), ConstraintParameters(graph, constraints, index, buffers, step, 0, 0), groups);
    for (const auto& topology : topologies)
    {
        if (topology.Draw.Links == 0 || int32(topology.Draw.Constraint) != index || !topology.bBuilt ||
            !topology.Points || !topology.Segments || !topology.Counters) continue;
        // The build's capacities, never an RDG/pool size (which rounds up).
        const auto pointCapacity = topology.Points->Desc.NumElements / 3;
        const auto segmentCapacity = topology.Segments->Desc.NumElements;
        auto parameters = ConstraintParameters(graph, constraints, index, buffers, step, 0, 0);
        parameters->LiberaGpuConstraintTopologyPoints = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Points));
        parameters->LiberaGpuConstraintTopologySegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
        parameters->LiberaGpuConstraintTopologyCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
        parameters->LiberaGpuConstraintLinkClass = topology.Draw.Links == 2 ? 1u : 0u;
        parameters->LiberaGpuConstraintSegmentCapacity = segmentCapacity;
        parameters->LiberaGpuConstraintPointCapacity = pointCapacity;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintGather.%d", step.ProfileName, index),
            TShaderMapRef<FLiberaGpuConstraintGatherCS>(shaderMap), parameters,
            FIntVector(int32(FMath::DivideAndRoundUp(FMath::Max(segmentCapacity, 1u), 64u)), 1, 1));
    }
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintLink.%d", step.ProfileName, index),
        TShaderMapRef<FLiberaGpuConstraintLinkCS>(shaderMap), ConstraintParameters(graph, constraints, index, buffers, step, 0, 0), groups);
}
