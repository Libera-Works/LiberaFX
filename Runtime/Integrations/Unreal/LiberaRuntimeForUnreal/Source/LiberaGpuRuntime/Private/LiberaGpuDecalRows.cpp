// #175 GPU Decal Renderer (docs/site/decal-renderer.md): once a frame, in one render command after the simulation, a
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

    // Render thread only.
    TUniquePtr<FRHIGPUBufferReadback> Readbacks[Ring];
    bool bPending[Ring] = {};
    uint32 Enqueued[Ring] = {};
    uint32 Bytes[Ring] = {};
    int32 Strides[Ring] = {};
    uint32 Sequence = 0;
    std::atomic<int32> Queued{0};
    // Shared with the game thread under Lock.
    FCriticalSection Lock;
    TArray<float> Rows;
    int32 Stride = 0;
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
            Rows = TArray<float>(data, int32(Bytes[newest] / 4u));
            Stride = Strides[newest];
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

bool ULiberaGpuEffectRuntime::RequestDecalRows(const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin,
    const FVector4d& cameraProjection, float time)
{
    check(IsInGameThread());
    if (!State || !bIsPlaying || !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.bDecal; }))
        return false;
    auto& slot = DecalReadbacks.FindOrAdd(flowId);
    if (!slot) slot = MakeShared<FLiberaGpuDecalReadback, ESPMode::ThreadSafe>();
    auto state = State.ToSharedRef();
    auto readback = slot.ToSharedRef();
    ENQUEUE_RENDER_COMMAND(LiberaGpuDecalRows)([state, readback, flowId, cameraInverseView, cameraOrigin, cameraProjection, time](
        FRHICommandListImmediate& commandList)
    {
        readback->TakeReadbacks();
        const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; });
        const auto count = state->Capacity;
        if (!step || count <= 0 || step->RenderStride <= 0) return;
        auto free = -1;
        for (int32 index = 0; index < FLiberaGpuDecalReadback::Ring && free < 0; ++index)
            if (!readback->bPending[index]) free = index;
        if (free < 0) return; // never wait: a busy ring skips this frame
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return;
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.DecalRows");
            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
            const auto customData = consumer->Owner->CustomBuffer() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->CustomBuffer())) : nullptr;
            const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, *step, cameraProjection);
            if (const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, GMaxRHIFeatureLevel,
                    *state->ProfileName, consumer->Owner->DrawnBase()))
            {
                if (!readback->Readbacks[free]) readback->Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.DecalRows"));
                readback->Bytes[free] = uint32(count) * uint32(step->RenderStride) * 4u;
                readback->Strides[free] = step->RenderStride;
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

bool ULiberaGpuEffectRuntime::ConsumeDecalRows(const FString& flowId, TArray<float>& rows, int32& stride, int32 slots[6])
{
    const auto* readback = DecalReadbacks.Find(flowId);
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId && item.bDecal; }) : nullptr;
    if (!readback || !*readback || !step) return false;
    {
        FScopeLock scope(&(*readback)->Lock);
        if (!(*readback)->bFresh) return false;
        (*readback)->bFresh = false;
        rows = MoveTemp((*readback)->Rows);
        stride = (*readback)->Stride;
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
