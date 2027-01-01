// GPU constraint solver (#108, #193, #469): Core makes its passes (LbGpuWork.h, #574), this file its buffers.
#include "LiberaGpuConstraints.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuTopology.h"
#include "LiberaGpuWork.h"

FLiberaGpuConstraintBuffers CreateLiberaGpuConstraintBuffers(FRDGBuilder& graph, const std::vector<liberafx::gpu_payload::Constraints>& constraints,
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
        buffers.Shapes.Add(constraint.shapeCount == 0 ? nullptr
            : CreateStructuredBuffer(graph, TEXT("LiberaGpu.ConstraintShapes"), sizeof(FVector4f), constraint.shapeCount * 2,
                constraint.shapes.data(), constraint.shapeCount * 2 * sizeof(FVector4f)));
    return buffers;
}

// What the lists of one Constraint are made from. The external buffers: 0 to 6 in the order of given, 7 its shapes, then the topologies'.
struct FLiberaGpuConstraintWork
{
    liberafx::gpu_work::ConstraintSettings Settings;
    liberafx::gpu_work::ConstraintStep Step;
    liberafx::gpu_work::ConstraintBuffers Buffers;
    TArray<FLiberaGpuWorkInput, TInlineAllocator<16, FRDGArrayAllocator>> Given;

    FLiberaGpuConstraintWork(const liberafx::gpu_payload::Constraints& c, int32 index, const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
    {
        Settings.iterations = c.iterations;
        Settings.substeps = c.substeps;
        Settings.idOffset = c.idOffset;
        Settings.prevOffset = c.prevOffset;
        Settings.restOffset = c.restOffset;
        Settings.invMassOffset = c.invMassOffset;
        Settings.linkOffset = c.linkOffset;
        Settings.restScaleOffset = c.restScaleOffset;
        Settings.tensionOffset = c.tensionOffset;
        Settings.shapeCount = c.shapeCount;
        Settings.compliance = c.compliance;
        Settings.bendCompliance = c.bendCompliance;
        Settings.damping = c.damping;
        Settings.breakStretch = c.breakStretch;
        Settings.collideRadius = c.collideRadius;
        Settings.collideFriction = c.collideFriction;
        Step.capacity = step.Capacity;
        Step.particleLayout = step.ParticleLayout;
        Step.spawnTotal = step.SpawnTotal;
        Step.spawnCount = step.SpawnCount;
        Step.constraint = uint32(index);
        Step.breakEvents = buffers.BreakEvents;
        Step.deltaTime = step.DeltaTime;
        Buffers = {0, 1, 2, 3, 4, 5, buffers.Shapes[index] ? 6u : liberafx::gpu_work::kLbUnbound};
        for (const auto buffer : {step.Particles, buffers.Scratch, buffers.Links, buffers.EmptyPoints, buffers.EmptyWords,
            buffers.Events, buffers.Shapes[index]}) Given.Add({buffer, nullptr});
    }
};

static liberafx::gpu_work::Builder& ConstraintBuilder()
{
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    return builder;
}

void AddLiberaGpuConstraintBeginPass(FRDGBuilder& graph, const std::vector<liberafx::gpu_payload::Constraints>& constraints,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
{
    if (constraints.empty()) return;
    const auto work = FLiberaGpuConstraintWork(constraints[0], 0, buffers, step);
    auto& builder = ConstraintBuilder();
    liberafx::gpu_work::addConstraintBegin(builder, work.Settings, work.Step, work.Buffers);
    AddLiberaGpuWork(graph, builder.view(), work.Given, nullptr, step.ProfileName);
}

void AddLiberaGpuConstraintSolvePasses(FRDGBuilder& graph, const std::vector<liberafx::gpu_payload::Constraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step)
{
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Constraints");
    const auto work = FLiberaGpuConstraintWork(constraints[index], index, buffers, step);
    auto& builder = ConstraintBuilder();
    liberafx::gpu_work::addConstraintSolve(builder, work.Settings, work.Step, work.Buffers);
    AddLiberaGpuWork(graph, builder.view(), work.Given, nullptr, step.ProfileName);
}

void AddLiberaGpuConstraintLinkPasses(FRDGBuilder& graph, const std::vector<liberafx::gpu_payload::Constraints>& constraints, int32 index,
    const FLiberaGpuConstraintBuffers& buffers, const FLiberaGpuConstraintStep& step, const TArray<FLiberaGpuTopology>& topologies)
{
    RDG_EVENT_SCOPE(graph, "LiberaGpu.ConstraintLinks");
    auto work = FLiberaGpuConstraintWork(constraints[index], index, buffers, step);
    auto gathers = TArray<liberafx::gpu_work::ConstraintGather, TInlineAllocator<4, FRDGArrayAllocator>>{};
    for (const auto& topology : topologies)
    {
        if (topology.Draw->links == 0 || int32(topology.Draw->constraint) != index || !topology.bBuilt ||
            !topology.Points || !topology.Segments || !topology.Counters) continue;
        const auto first = uint32(work.Given.Num());
        for (const auto& buffer : {topology.Points, topology.Segments, topology.Counters}) work.Given.Add({graph.RegisterExternalBuffer(buffer), nullptr});
        // The build's capacities, never an RDG/pool size (which rounds up).
        gathers.Add({first, first + 1, first + 2, topology.Segments->Desc.NumElements, topology.Points->Desc.NumElements / 3,
            topology.Draw->links == 2 ? 1u : 0u});
    }
    auto& builder = ConstraintBuilder();
    liberafx::gpu_work::addConstraintLinks(builder, work.Settings, work.Step, work.Buffers, gathers.GetData(), uint32(gathers.Num()));
    AddLiberaGpuWork(graph, builder.view(), work.Given, nullptr, step.ProfileName);
}
