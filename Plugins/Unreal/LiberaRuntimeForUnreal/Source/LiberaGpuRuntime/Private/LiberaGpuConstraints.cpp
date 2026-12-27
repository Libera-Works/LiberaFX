// GPU constraint solver (#108, #193, #469): Core makes its passes (LbGpuWork.h, #574), this file its buffers.
#include "LiberaGpuConstraints.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuTopology.h"
#include "LiberaGpuWork.h"

uint32 LiberaGpuConstraintSpawnTotal(uint32 previousTotal, uint32 spawnStart, uint32 spawnCount, uint32 capacity)
{
    return liberafx::gpu_work::constraintSpawnTotal(previousTotal, spawnStart, spawnCount, capacity);
}

FLiberaGpuConstraintBuffers CreateLiberaGpuConstraintBuffers(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints,
    TRefCountPtr<FRDGPooledBuffer>& links, uint32 capacity)
{
    auto buffers = FLiberaGpuConstraintBuffers{};
    buffers.Scratch = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), FMath::Max(5u * capacity, 5u)),
        TEXT("LiberaGpu.ConstraintPositions"));
    const auto words = liberafx::gpu_work::constraintLinkWords(capacity); // zero at creation (no links yet)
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

// What the lists of one Constraint are made from. The external buffers: 0 to 6 in the order of given, 7 its shapes, then the topologies'.
struct FLiberaGpuConstraintWork
{
    liberafx::gpu_work::ConstraintSettings Settings;
    liberafx::gpu_work::ConstraintStep Step;
    liberafx::gpu_work::ConstraintBuffers Buffers;
    TArray<FLiberaGpuWorkInput, TInlineAllocator<16, FRDGArrayAllocator>> Given;

    FLiberaGpuConstraintWork(const FLiberaGpuConstraints& c, int32 index, const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
    {
        Settings.iterations = c.Iterations;
        Settings.substeps = c.Substeps;
        Settings.idOffset = c.IdOffset;
        Settings.prevOffset = c.PrevOffset;
        Settings.restOffset = c.RestOffset;
        Settings.invMassOffset = c.InvMassOffset;
        Settings.linkOffset = c.LinkOffset;
        Settings.restScaleOffset = c.RestScaleOffset;
        Settings.tensionOffset = c.TensionOffset;
        Settings.shapeCount = uint32(c.Shapes.Num() / 2);
        Settings.compliance = c.Compliance;
        Settings.bendCompliance = c.BendCompliance;
        Settings.damping = c.Damping;
        Settings.breakStretch = c.BreakStretch;
        Settings.collideRadius = c.CollideRadius;
        Settings.collideFriction = c.CollideFriction;
        Step.capacity = step.Capacity;
        Step.customStride = step.CustomStride;
        Step.spawnTotal = step.SpawnTotal;
        Step.spawnCount = step.SpawnCount;
        Step.constraint = uint32(index);
        Step.breakEvents = buffers.BreakEvents;
        Step.deltaTime = step.DeltaTime;
        Buffers = {0, 1, 2, 3, 4, 5, 6, buffers.Shapes[index] ? 7u : liberafx::gpu_work::kLbUnbound};
        for (const auto buffer : {step.Particles, step.CustomData, buffers.Scratch, buffers.Links, buffers.EmptyPoints, buffers.EmptyWords,
            buffers.Events, buffers.Shapes[index]}) Given.Add({buffer, nullptr});
    }
};

static liberafx::gpu_work::Builder& ConstraintBuilder()
{
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    return builder;
}

void AddLiberaGpuConstraintBeginPass(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
{
    if (constraints.IsEmpty()) return;
    const auto work = FLiberaGpuConstraintWork(constraints[0], 0, buffers, step);
    auto& builder = ConstraintBuilder();
    liberafx::gpu_work::addConstraintBegin(builder, work.Settings, work.Step, work.Buffers);
    AddLiberaGpuWork(graph, builder.view(), work.Given, nullptr, step.ProfileName);
}

void AddLiberaGpuConstraintSolvePasses(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
{
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Constraints");
    const auto work = FLiberaGpuConstraintWork(constraints[index], index, buffers, step);
    auto& builder = ConstraintBuilder();
    liberafx::gpu_work::addConstraintSolve(builder, work.Settings, work.Step, work.Buffers);
    AddLiberaGpuWork(graph, builder.view(), work.Given, nullptr, step.ProfileName);
}

void AddLiberaGpuConstraintLinkPasses(FRDGBuilder& graph, const TArray<FLiberaGpuConstraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step, const TArray<FLiberaGpuTopology>& topologies)
{
    RDG_EVENT_SCOPE(graph, "LiberaGpu.ConstraintLinks");
    auto work = FLiberaGpuConstraintWork(constraints[index], index, buffers, step);
    auto gathers = TArray<liberafx::gpu_work::ConstraintGather, TInlineAllocator<4, FRDGArrayAllocator>>{};
    for (const auto& topology : topologies)
    {
        if (topology.Draw.Links == 0 || int32(topology.Draw.Constraint) != index || !topology.bBuilt ||
            !topology.Points || !topology.Segments || !topology.Counters) continue;
        const auto first = uint32(work.Given.Num());
        for (const auto& buffer : {topology.Points, topology.Segments, topology.Counters}) work.Given.Add({graph.RegisterExternalBuffer(buffer), nullptr});
        // The build's capacities, never an RDG/pool size (which rounds up).
        gathers.Add({first, first + 1, first + 2, topology.Segments->Desc.NumElements, topology.Points->Desc.NumElements / 3,
            topology.Draw.Links == 2 ? 1u : 0u});
    }
    auto& builder = ConstraintBuilder();
    liberafx::gpu_work::addConstraintLinks(builder, work.Settings, work.Step, work.Buffers, gathers.GetData(), uint32(gathers.Num()));
    AddLiberaGpuWork(graph, builder.view(), work.Given, nullptr, step.ProfileName);
}
