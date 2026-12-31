#pragma once
#include "Gpu/LiberaGpuCpuSprites.h"
#include "LiberaGpuAsyncReadback.h"

// Auto bounds (cpu-particle-speed.md, "Bounds"): how far the drawn instances reach past the CPU position box of their
// frame. #310: gpu-instance-reach reduces them to one number on the GPU and only its bytes are downloaded. The render
// thread queues and reads the downloads; the game thread reads the margin. One draw's copies for several views (or LOD
// Fade groups) share this and update it once each in one graph, so a slot queued by the first copy must not look finished
// to the second (#306).
struct LIBERAGPURUNTIME_API FLiberaGpuCpuSpriteBounds
{
    static constexpr int32 kLbSlots = 2;
    FLiberaGpuAsyncBufferReadback Readbacks[kLbSlots];
    bool bPending[kLbSlots]{};
    mutable FCriticalSection Lock;
    liberafx::CpuSpriteGpuReachTracker Reach;

    // Render thread: reads the finished downloads, then measures instances (count instances, 4 float4 each) when a slot
    // is free. #375: when step passes World Offset, the longest one of outputs' frame.Count rows is added, because the material
    // may move every vertex that far. Returns the slot it queued; -1 when it queued none (the reach then stays what the last download gave).
    int32 Update(FRDGBuilder& graph, FRDGBufferRef instances, uint32 count, const FLiberaGpuCpuSpriteFrame& frame,
        const FLiberaGpuFlowStep& step, FRDGBufferRef outputs);
};
