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

void FLiberaGpuState::AddTopologyPasses(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef drawn, FRDGBufferRef customData, float time,
    ELiberaGpuTopologyStage stage, int32 linkGroup)
{
    if (Topologies.IsEmpty()) return;
    // #92: topologies are built in effect world. #286: one Draw Matrix per point, the drawer's: a Direct Draw's card
    // builds with its own Draw Matrix alone, any other card with this system's.
    const auto systemDraw = EffectToHost.Inverse() * DrawTransform;
    for (auto& topology : Topologies)
    {
        // #469: the link topologies run inside the step, before their Constraint; every other topology after it.
        if ((topology.Draw.Links != 0 ? int32(topology.Draw.Group) : INDEX_NONE) != linkGroup) continue;
        if (topology.Draw.bPublishOnly && stage == ELiberaGpuTopologyStage::Frame) continue; // whole after its step
        topology.PointsToEffect = topology.Draw.bDirect ? topology.OwnDraw : topology.OwnDraw * systemDraw;
        AddLiberaGpuTopologyBuildPasses(graph, topology, particles, drawn, ParticleLayout, customData, CustomFloatStride, Capacity, time, stage, *ProfileName);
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
        resources->CustomData ? graph.RegisterExternalBuffer(resources->CustomData) : nullptr, TopologyTime, ELiberaGpuTopologyStage::Frame);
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
    if (resources->PoolSlot) // #278: the slot's custom data beside the mix, so the draws read both at base 0
    {
        const auto words = uint64(resources->PoolSlot->Chunk->CustomWords);
        const auto custom = resources->BlendedCustom ? graph.RegisterExternalBuffer(resources->BlendedCustom)
            : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(FMath::Max<uint64>(1, words))), TEXT("LiberaGpu.BlendedCustom"));
        if (words > 0)
            AddCopyBufferPass(graph, custom, 0, graph.RegisterExternalBuffer(resources->CustomBuffer()),
                uint64(resources->PoolSlot->Place.slot) * words * 4, words * 4);
        resources->BlendedCustom = graph.ConvertToExternalBuffer(custom);
    }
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

#if !UE_BUILD_SHIPPING
bool ULiberaGpuEffectRuntime::ReadRenderBlendForTest(int32 count, TArray<uint8>& previous, TArray<uint8>& drawn,
    bool& blended, FString& report)
{
    blended = false;
    if (!State || count <= 0 || count > State->Capacity)
    {
        report = TEXT("No GPU particles to read.");
        return false;
    }
    previous.SetNumZeroed(count * liberafx::gpu::kLbGpuFullParticleBytes);
    drawn.SetNumZeroed(count * liberafx::gpu::kLbGpuFullParticleBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuRenderBlendReadback)(
        [state = State, &previous, &drawn, &blended, &copied](FRHICommandListImmediate& commandList)
        {
            const auto& resources = state->ParticleResources;
            blended = resources->bBlended;
            if (!resources->PreviousParticles || !resources->DrawnParticles()) return;
            const auto read = [&](const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, TArray<uint8>& bytes)
            {
                const auto size = uint32(bytes.Num() / liberafx::gpu::kLbGpuFullParticleBytes) * state->ParticleBytes();
                FRHIGPUBufferReadback readback(TEXT("LiberaGpu.RenderBlendTest"));
                FRDGBuilder graph(commandList);
                AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, buffer, base, uint32(state->Capacity), state->ParticleLayout), size);
                graph.Execute();
                if (!WaitForLiberaGpuReadback(commandList, readback)) return false;
                const auto* data = readback.Lock(size);
                if (data) liberafx::gpu::fullGpuParticles(bytes.GetData(), data, size / state->ParticleBytes(), state->ParticleLayout);
                readback.Unlock();
                return data != nullptr;
            };
            copied = read(resources->PreviousParticles, 0, previous) && read(resources->DrawnParticles(), resources->DrawnBase(), drawn);
        });
    FlushRenderingCommands();
    if (!copied) report = TEXT("The previous or drawn particles could not be read back.");
    return copied;
}
#endif
