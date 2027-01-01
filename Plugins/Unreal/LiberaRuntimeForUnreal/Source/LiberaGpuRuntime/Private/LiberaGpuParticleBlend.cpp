// #250 fixed-step render interpolation of GPU particles (docs/design/time-determinism.md, "Fixed step"). Just before the
// last step of a frame the particle buffer is copied (PreviousParticles); after the frame's steps
// LiberaGpuParticleBlend.usf (shader SDK gpu-particle-blend) mixes that copy with the last step by the clock's alpha into
// BlendedParticles, which every draw-side pass of the frame reads (FLiberaGpuParticleResources::DrawnParticles). The
// simulation, Fields and Point Sets keep reading Particles; ribbons take what joins what from Particles and show the drawn
// ones (#277, ELiberaGpuTopologyStage).
#include "LiberaGpuState.h"
#include "LiberaGpuWork.h"

void FLiberaGpuState::CaptureRenderPrevious(FRHICommandListImmediate& commandList)
{
    const auto& resources = ParticleResources;
    if (bFluid2D || Volume || Capacity <= 0 || !resources->bStepped) return; // nothing to mix with before the first step
    FRDGBuilder graph(commandList);
    const auto particles = graph.RegisterExternalBuffer(resources->ParticleBuffer());
    const auto previous = resources->PreviousParticles ? graph.RegisterExternalBuffer(resources->PreviousParticles)
        : graph.CreateBuffer(LiberaGpuParticlesDesc(uint32(Capacity), ParticleLayout), TEXT("LiberaGpu.PreviousParticles"));
    // #278: a pooled system's slot.
    AddCopyBufferPass(graph, previous, 0, particles, uint64(resources->ParticleBase()) * ParticleBytes(), uint64(Capacity) * ParticleBytes());
    resources->PreviousParticles = graph.ConvertToExternalBuffer(previous);
    graph.Execute();
}

void FLiberaGpuState::AddTopologyPasses(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef drawn, float time,
    ELiberaGpuTopologyStage stage, int32 linkGroup)
{
    if (Topologies.IsEmpty()) return;
    // #92: topologies are built in effect world. #286: one Draw Matrix per point, the drawer's: a Direct Draw's card
    // builds with its own Draw Matrix alone, any other card with this system's.
    const auto systemDraw = EffectToHost.Inverse() * DrawTransform;
    for (auto& topology : Topologies)
    {
        // #469: the link topologies run inside the step, before their Constraint; every other topology after it.
        if ((topology.Draw->links != 0 ? int32(topology.Draw->group) : INDEX_NONE) != linkGroup) continue;
        if (topology.Draw->publishOnly && stage == ELiberaGpuTopologyStage::Frame) continue; // whole after its step
        topology.PointsToEffect = topology.Draw->direct ? topology.OwnDraw : topology.OwnDraw * systemDraw;
        AddLiberaGpuTopologyBuildPasses(graph, topology, particles, drawn, ParticleLayout, Capacity, time, stage, *ProfileName);
    }
}

void FLiberaGpuState::BlendRender(FRHICommandListImmediate& commandList, float alpha)
{
    bBlendsRender = true;
    MixParticles(commandList, alpha);
    const auto& resources = ParticleResources;
    if (Topologies.IsEmpty() || bFluid2D || Volume || Capacity <= 0 || !resources->Particles) return;
    // A system with topologies is never pooled (CanJoin), so both buffers start at its particle 0.
    FRDGBuilder graph(commandList);
    AddTopologyPasses(graph, graph.RegisterExternalBuffer(resources->Particles), graph.RegisterExternalBuffer(resources->DrawnParticles()),
        ScopeTime, ELiberaGpuTopologyStage::Frame);
    graph.Execute();
}

void FLiberaGpuState::MixParticles(FRHICommandListImmediate& commandList, float alpha)
{
    const auto& resources = ParticleResources;
    resources->bBlended = false;
    if (alpha < 0 || !FMath::IsFinite(alpha) || bFluid2D || Volume || Capacity <= 0 || !resources->ParticleBuffer() ||
        !resources->PreviousParticles)
        return;
    FRDGBuilder graph(commandList);
    const auto drawn = resources->BlendedParticles ? graph.RegisterExternalBuffer(resources->BlendedParticles)
        : graph.CreateBuffer(LiberaGpuParticlesDesc(uint32(Capacity), ParticleLayout), TEXT("LiberaGpu.BlendedParticles"));
    auto input = liberafx::gpu_work::ParticleBlendInput{};
    input.capacity = uint32(Capacity);
    input.particleBase = resources->ParticleBase(); // #278
    input.particleLayout = ParticleLayout;
    input.alpha = alpha;
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    liberafx::gpu_work::addParticleBlend(builder, input, 0, 1, 2);
    AddLiberaGpuWork(graph, builder.view(), {{graph.RegisterExternalBuffer(resources->ParticleBuffer()), nullptr},
        {graph.RegisterExternalBuffer(resources->PreviousParticles), nullptr}, {drawn, nullptr}}, nullptr, *ProfileName);
    resources->BlendedParticles = graph.ConvertToExternalBuffer(drawn);
    graph.Execute();
    resources->bBlended = true;
}

void ULiberaGpuEffectRuntime::CaptureRenderPrevious()
{
    check(IsInGameThread());
    if (!bIsPlaying || !State || State->bFluid2D || State->Volume) return;
    if (LiberaGpuQueueBatchedRenderStep(State, FLiberaGpuBatchEntry::EKind::CapturePrevious, -1)) return; // #278
    ENQUEUE_RENDER_COMMAND(LiberaGpuCaptureRenderPrevious)([state = State](FRHICommandListImmediate& commandList)
    {
        state->CaptureRenderPrevious(commandList);
    });
}

void ULiberaGpuEffectRuntime::SetRenderBlend(float alpha)
{
    check(IsInGameThread());
    if (!State || State->bFluid2D || State->Volume) return;
    if (LiberaGpuQueueBatchedRenderStep(State, FLiberaGpuBatchEntry::EKind::Blend, alpha)) return; // #278
    ENQUEUE_RENDER_COMMAND(LiberaGpuSetRenderBlend)([state = State, alpha](FRHICommandListImmediate& commandList)
    {
        state->BlendRender(commandList, alpha);
    });
}

