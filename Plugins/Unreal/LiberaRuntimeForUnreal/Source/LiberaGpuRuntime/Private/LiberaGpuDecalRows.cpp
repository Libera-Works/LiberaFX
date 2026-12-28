// #175 GPU Decal Renderer (docs/site/decal-renderer.md) and the engine lights of a GPU Light Renderer (#150): once a frame, in one render command after the simulation, a
// decal step's Render Graph runs for the render camera (LiberaGpuRenderGraph.usf; dead slots write zero rows) and the
// whole output buffer is copied asynchronously into a ring of three readbacks (a busy ring skips the frame and never
// waits, as the #140 Point Set readback). The game thread takes the newest finished rows and places engine decals
// (LiberaSpawnableRenderGpu.cpp); decals follow the particles a few frames late.
#include "LiberaGpuState.h"
#include "RHIGPUReadback.h"
#include "RenderGraphUtils.h"

struct FLiberaGpuDecalReadback
{
    static constexpr int32 Ring = 3;
    explicit FLiberaGpuDecalReadback(const FString& flowId) : FlowId(flowId) {}
    const FString FlowId;

    // Render thread only.
    TUniquePtr<FRHIGPUBufferReadback> Readbacks[Ring];
    bool bPending[Ring] = {};
    uint32 Enqueued[Ring] = {};
    uint32 Bytes[Ring] = {};
    int32 Strides[Ring] = {};
    uint64 Tickets[Ring] = {};
    uint32 Sequence = 0;
    std::atomic<int32> Queued{0};
    // Shared with the game thread under Lock.
    FCriticalSection Lock;
    TArray<float> Rows;
    int32 Stride = 0;
    uint64 Ticket = 0;
    bool bFresh = false;

    // Render thread: the newest finished copy is handed over; older finished ones are dropped.
    void TakeReadbacks()
    {
        auto newest = -1;
        for (int32 index = 0; index < Ring; ++index)
            if (bPending[index] && Readbacks[index]->IsReady() && (newest < 0 || Enqueued[index] > Enqueued[newest])) newest = index;
        if (newest < 0) return;
        if (const auto* data = static_cast<const float*>(Readbacks[newest]->Lock(Bytes[newest])))
        {
            FScopeLock scope(&Lock);
            Rows.Reset();
            Rows.Append(data, int32(Bytes[newest] / 4u));
            Stride = Strides[newest];
            Ticket = Tickets[newest];
            bFresh = true;
        }
        Readbacks[newest]->Unlock();
        for (int32 index = 0; index < Ring; ++index)
            if (bPending[index] && Enqueued[index] <= Enqueued[newest]) bPending[index] = false;
    }
};

TArray<FString> ULiberaGpuEffectRuntime::GetDecalSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bDecal) steps.Add(step.Id);
    return steps;
}

TArray<FString> ULiberaGpuEffectRuntime::GetLightSteps() const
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
        const auto render = State->RenderView(view.CameraInverseView, view.CameraOrigin, view.Time, *step, view.CameraProjection);
        if (!kept.IsValid())
        {
            const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(State->ParticleResources);
            if (!consumer || !consumer->Owner->ParticleBuffer()) return false;
            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
            const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
            const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, GMaxRHIFeatureLevel,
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

LiberaFakeLights::FRowSourceRef ULiberaGpuEffectRuntime::LightSource(const FString& flowId)
{
    check(IsInGameThread());
    if (!State || !bIsPlaying) return nullptr;
    if (const auto* known = LightSources.Find(flowId)) return *known;
    return LightSources.Add(flowId, LiberaFakeLights::FRowSourceRef(MakeShared<FLiberaGpuLightSource, ESPMode::ThreadSafe>(State.ToSharedRef(), flowId)));
}

bool ULiberaGpuEffectRuntime::RequestDecalRows(const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin,
    const FVector4d& cameraProjection, float time, uint64 ticket)
{
    check(IsInGameThread());
    if (!State || !bIsPlaying || !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.MakesObjects(); }))
        return false;
    auto& slot = DecalReadbacks.FindOrAdd(flowId);
    if (!slot) slot = MakeShared<FLiberaGpuDecalReadback, ESPMode::ThreadSafe>(flowId);
    auto state = State.ToSharedRef();
    auto readback = slot.ToSharedRef();
    ENQUEUE_RENDER_COMMAND(LiberaGpuDecalRows)([state, readback, cameraInverseView, cameraOrigin, cameraProjection, time, ticket](
        FRHICommandListImmediate& commandList)
    {
        readback->TakeReadbacks();
        const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == readback->FlowId; });
        const auto count = state->Capacity;
        if (!step || count <= 0 || step->RenderStride <= 0) return;
        auto free = -1;
        for (int32 index = 0; index < FLiberaGpuDecalReadback::Ring && free < 0; ++index)
            if (!readback->bPending[index]) free = index;
        if (free < 0) return; // never wait: a busy ring skips this frame
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return;
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.DecalRows");
            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
            const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
            const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, *step, cameraProjection);
            if (const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, GMaxRHIFeatureLevel,
                    *state->ProfileName, consumer->Owner->DrawnBase()))
            {
                if (!readback->Readbacks[free]) readback->Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.DecalRows"));
                readback->Bytes[free] = uint32(count) * uint32(step->RenderStride) * 4u;
                readback->Strides[free] = step->RenderStride;
                readback->Tickets[free] = ticket;
                AddEnqueueCopyPass(graph, readback->Readbacks[free].Get(), outputs, readback->Bytes[free]);
                readback->Enqueued[free] = ++readback->Sequence;
                readback->bPending[free] = true;
                ++readback->Queued;
            }
        }
        graph.Execute();
    });
    return true;
}

bool ULiberaGpuEffectRuntime::ConsumeDecalRows(const FString& flowId, TArray<float>& rows, int32& stride, int32 slots[6], uint64* outTicket)
{
    const auto* readback = DecalReadbacks.Find(flowId);
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId && item.MakesObjects(); }) : nullptr;
    if (!readback || !*readback || !step) return false;
    {
        FScopeLock scope(&(*readback)->Lock);
        if (!(*readback)->bFresh) return false;
        (*readback)->bFresh = false;
        Swap(rows, (*readback)->Rows); // both arrays keep their memory
        stride = (*readback)->Stride;
        if (outTicket) *outTicket = (*readback)->Ticket;
    }
    if (stride != step->RenderStride) return false; // rows of an earlier program
    const int32 offsets[6] = {step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot, step->RenderZAxisSlot,
        step->RenderScaleSlot, step->RenderColorSlot};
    for (auto index = 0; index < 6; ++index) slots[index] = offsets[index];
    return true;
}

int32 ULiberaGpuEffectRuntime::GetDecalReadbacksQueued(const FString& flowId) const
{
    const auto* readback = DecalReadbacks.Find(flowId);
    return readback && *readback ? (*readback)->Queued.load() : 0;
}
