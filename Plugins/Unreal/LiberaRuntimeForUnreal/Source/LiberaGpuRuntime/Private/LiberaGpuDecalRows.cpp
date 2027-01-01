// #175 GPU Decal Renderer (docs/site/decal-renderer.md) and the engine lights of a GPU Light Renderer (#150): once a frame, in one render command after the simulation, a
// decal step's Render Graph runs for the render camera (LiberaGpuRenderGraph.usf; dead slots write zero rows) and the
// whole output buffer is read back (LbReadbacks.h; with all copies on their way the frame is skipped, it never waits).
// The game thread takes the newest rows and places engine decals
// (LiberaSpawnableRenderGpu.cpp); decals follow the particles a few frames late.
#include "LiberaGpuState.h"
#include "LiberaGpuCopies.h"

TArray<FString> FLiberaGpuEffectRuntime::GetDecalSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bDecal) steps.Add(step.Id);
    return steps;
}

TArray<FString> FLiberaGpuEffectRuntime::GetLightSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bLight) steps.Add(step.Id);
    return steps;
}

class FLiberaGpuLightSource final : public LiberaFakeLights::FRowSource
{
public:
    FLiberaGpuLightSource(const TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe>& state, const FString& flowId) : State(state), FlowId(flowId) {}

    virtual bool Rows(FRDGBuilder& graph, const LiberaFakeLights::FRowView& view, TRefCountPtr<FRDGPooledBuffer>& kept,
        LiberaFakeLights::FRows& out) override
    {
        const auto* step = State->Flow.FindByPredicate([&](const auto& item) { return item.Id == FlowId && item.bLight; });
        const auto count = State->Capacity;
        if (!step || count <= 0 || step->RenderStride <= 0) return false;
        const auto render = State->RenderView(view.CameraInverseView, view.CameraOrigin, *step, view.CameraProjection);
        if (!kept.IsValid())
        {
            const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(State->ParticleResources);
            if (!consumer || !consumer->Owner->ParticleBuffer()) return false;
            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
            const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, count, render, GMaxRHIFeatureLevel,
                *State->ProfileName, consumer->Owner->DrawnBase());
            if (!outputs) return false;
            kept = graph.ConvertToExternalBuffer(outputs);
        }
        out.Outputs = graph.RegisterExternalBuffer(kept);
        out.Count = uint32(count);
        out.Stride = uint32(step->RenderStride);
        out.Slots = FUintVector4(uint32(step->RenderPositionSlot), uint32(step->RenderRightSlot), uint32(step->RenderUpSlot), uint32(step->RenderZAxisSlot));
        // Effect space to Unreal's world, for row vectors.
        FVector4f rows[6];
        LiberaGpuInstanceRows(render, true, rows);
        out.ToWorld = FMatrix::Identity;
        for (auto row = 0; row < 3; ++row)
        {
            for (auto column = 0; column < 4; ++column) out.ToWorld.M[column][row] = rows[row][column];
            out.ToWorld.M[3][row] += State->HostOrigin[row];
        }
        return true;
    }

private:
    TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe> State;
    FString FlowId;
};

LiberaFakeLights::FRowSourceRef FLiberaGpuEffectRuntime::LightSource(const FString& flowId)
{
    check(IsInGameThread());
    if (!State || !bIsPlaying) return nullptr;
    if (const auto* known = LightSources.Find(flowId)) return *known;
    return LightSources.Add(flowId, LiberaFakeLights::FRowSourceRef(MakeShared<FLiberaGpuLightSource, ESPMode::ThreadSafe>(State.ToSharedRef(), flowId)));
}

bool FLiberaGpuEffectRuntime::RequestDecalRows(const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin,
    const FVector4d& cameraProjection, uint64 ticket)
{
    check(IsInGameThread());
    const auto* wanted = State && bIsPlaying ? State->Flow.FindByPredicate([&](const auto& step) { return step.Id == flowId && step.MakesObjects(); }) : nullptr;
    if (!wanted) return false;
    const auto bytes = std::size_t(FMath::Max(State->Capacity, 0)) * std::size_t(FMath::Max(wanted->RenderStride, 0)) * 4u;
    if (bytes == 0) return true;
    LiberaGpuCopies::Collect();
    auto& readback = DecalReadbacks.FindOrAdd(flowId);
    if (!readback || readback->bytes() != bytes) readback = liberafx::gpu::Readback::create(liberafx::gpu::loneReadbacks(), bytes);
    ENQUEUE_RENDER_COMMAND(LiberaGpuDecalRows)([state = State.ToSharedRef(), readback, step = wanted, cameraInverseView, cameraOrigin, cameraProjection, ticket](
        FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return;
        auto stamp = liberafx::gpu::ReadbackStamp{};
        FMemory::Memcpy(stamp.data(), &ticket, sizeof(ticket));
        const auto tag = readback->ask(true, stamp);
        if (tag == 0) return;
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.DecalRows");
            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
            const auto render = state->RenderView(cameraInverseView, cameraOrigin, *step, cameraProjection);
            if (const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, state->Capacity, render, GMaxRHIFeatureLevel,
                    *state->ProfileName, consumer->Owner->DrawnBase()))
                LiberaGpuCopies::Enqueue(graph, outputs, uint32(readback->bytes()), tag);
            else readback->lose(tag);
        }
        graph.Execute();
    });
    return true;
}

bool FLiberaGpuEffectRuntime::ConsumeDecalRows(const FString& flowId, TArray<float>& rows, int32& stride, int32 slots[6], uint64* outTicket)
{
    const auto* readback = DecalReadbacks.Find(flowId);
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId && item.MakesObjects(); }) : nullptr;
    if (!readback || !step) return false;
    const auto taken = (*readback)->consume([&](const std::uint8_t* bytes, const liberafx::gpu::ReadbackStamp& stamp, std::uint32_t)
    {
        rows.SetNumUninitialized(int32((*readback)->bytes() / sizeof(float)), EAllowShrinking::No);
        FMemory::Memcpy(rows.GetData(), bytes, (*readback)->bytes());
        if (outTicket) FMemory::Memcpy(outTicket, stamp.data(), sizeof(*outTicket));
    });
    if (!taken) return false;
    stride = step->RenderStride;
    if (rows.Num() != State->Capacity * stride) return false; // rows of an earlier program
    const int32 offsets[6] = {step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot, step->RenderZAxisSlot,
        step->RenderScaleSlot, step->RenderColorSlot};
    for (auto index = 0; index < 6; ++index) slots[index] = offsets[index];
    return true;
}

