// #250 fixed-step render interpolation of GPU particles (docs/design/time-determinism.md, "Fixed step"). Just before the
// last step of a frame the particle buffer is copied (PreviousParticles); after the frame's steps
// LiberaGpuParticleBlend.usf (shader SDK gpu-particle-blend) mixes that copy with the last step by the clock's alpha into
// BlendedParticles, which every draw-side pass of the frame reads (FLiberaGpuParticleResources::DrawnParticles). The
// simulation, Fields and Point Sets keep reading Particles; ribbons take what joins what from Particles and show the drawn
// ones (#277, ELiberaGpuTopologyStage).
#include "LiberaGpuState.h"

using liberafx::gpu::kLbGpuParticleStrideBytes;

class FLiberaGpuParticleBlendCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuParticleBlendCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuParticleBlendCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuParticleBlend (gpu-particle-blend).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaParticle>, LiberaGpuParticleBlendParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaParticle>, LiberaGpuParticleBlendPrevious)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaParticle>, LiberaGpuParticleBlendDrawn)
        SHADER_PARAMETER(uint32, LiberaGpuParticleBlendCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuParticleBlendParticleBase) // #278: the system's first particle in its pool
        SHADER_PARAMETER(float, LiberaGpuParticleBlendAlpha)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuParticleBlendCS, "/LiberaGpu/Private/LiberaGpuParticleBlend.usf", "Blend", SF_Compute);

void FLiberaGpuState::CaptureRenderPrevious(FRHICommandListImmediate& commandList)
{
    const auto& resources = ParticleResources;
    if (bFluid2D || Volume || Capacity <= 0 || !resources->ParticleBuffer()) return;
    FRDGBuilder graph(commandList);
    const auto particles = graph.RegisterExternalBuffer(resources->ParticleBuffer());
    const auto previous = resources->PreviousParticles ? graph.RegisterExternalBuffer(resources->PreviousParticles)
        : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(kLbGpuParticleStrideBytes, uint32(Capacity)), TEXT("LiberaGpu.PreviousParticles"));
    // #278: a pooled system's slot.
    AddCopyBufferPass(graph, previous, 0, particles, uint64(resources->ParticleBase()) * kLbGpuParticleStrideBytes, uint64(Capacity) * kLbGpuParticleStrideBytes);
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
        if ((topology.Draw.Links != 0 ? int32(topology.Draw.Group) : INDEX_NONE) != linkGroup) continue;
        if (topology.Draw.bPublishOnly && stage == ELiberaGpuTopologyStage::Frame) continue; // whole after its step
        topology.PointsToEffect = topology.Draw.bDirect ? topology.OwnDraw : topology.OwnDraw * systemDraw;
        AddLiberaGpuTopologyBuildPasses(graph, topology, particles, drawn, Capacity, time, stage, *ProfileName);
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
        TopologyTime, ELiberaGpuTopologyStage::Frame);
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
        : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(kLbGpuParticleStrideBytes, uint32(Capacity)), TEXT("LiberaGpu.BlendedParticles"));
    auto* parameters = graph.AllocParameters<FLiberaGpuParticleBlendCS::FParameters>();
    parameters->LiberaGpuParticleBlendParticles = graph.CreateSRV(graph.RegisterExternalBuffer(resources->ParticleBuffer()));
    parameters->LiberaGpuParticleBlendParticleBase = resources->ParticleBase(); // #278
    parameters->LiberaGpuParticleBlendPrevious = graph.CreateSRV(graph.RegisterExternalBuffer(resources->PreviousParticles));
    parameters->LiberaGpuParticleBlendDrawn = graph.CreateUAV(drawn);
    parameters->LiberaGpuParticleBlendCapacity = uint32(Capacity);
    parameters->LiberaGpuParticleBlendAlpha = FMath::Min(alpha, 1.0f);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ParticleBlend", *ProfileName),
        TShaderMapRef<FLiberaGpuParticleBlendCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), parameters,
        FIntVector(FMath::DivideAndRoundUp(Capacity, 64), 1, 1));
    resources->BlendedParticles = graph.ConvertToExternalBuffer(drawn);
    if (resources->PoolSlot) // #278: the slot's custom data beside the mix, so the draws read both at base 0
    {
        const auto words = uint64(resources->PoolSlot->Pool->CustomWords);
        const auto custom = resources->BlendedCustom ? graph.RegisterExternalBuffer(resources->BlendedCustom)
            : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(FMath::Max<uint64>(1, words))), TEXT("LiberaGpu.BlendedCustom"));
        if (words > 0)
            AddCopyBufferPass(graph, custom, 0, graph.RegisterExternalBuffer(resources->CustomBuffer()),
                uint64(resources->PoolSlot->Slot) * words * 4, words * 4);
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
    previous.SetNumZeroed(count * kLbGpuParticleStrideBytes);
    drawn.SetNumZeroed(count * kLbGpuParticleStrideBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuRenderBlendReadback)(
        [state = State, &previous, &drawn, &blended, &copied](FRHICommandListImmediate& commandList)
        {
            const auto& resources = state->ParticleResources;
            blended = resources->bBlended;
            if (!resources->PreviousParticles || !resources->DrawnParticles()) return;
            const auto read = [&](const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, TArray<uint8>& bytes)
            {
                FRHIGPUBufferReadback readback(TEXT("LiberaGpu.RenderBlendTest"));
                FRDGBuilder graph(commandList);
                AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, buffer, base, uint32(state->Capacity)), bytes.Num());
                graph.Execute();
                if (!WaitForLiberaGpuReadback(commandList, readback)) return false;
                const auto* data = readback.Lock(bytes.Num());
                if (data) FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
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
