#pragma once
#include "Async/ParallelFor.h"
#include "Gpu/LiberaGpuCpuSprites.h"
#include "LiberaGpuAsyncReadback.h"

// Auto bounds (cpu-particle-speed.md, "Bounds"): the instance downloads in flight, each with the CPU position box of
// the frame it drew, and how far the sprites reached past it. The render thread queues and reads the downloads; the
// game thread reads the margin. One draw's copies for several views (or LOD Fade groups) share this and update it once
// each in one graph, so a slot queued by the first copy must not look finished to the second (#306).
struct FLiberaGpuCpuSpriteBounds
{
    static constexpr int32 kLbSlots = 2;
    FLiberaGpuAsyncBufferReadback Readbacks[kLbSlots];
    liberafx::CpuSpriteGpuBox Positions[kLbSlots];
    uint32 Instances[kLbSlots]{};
    bool bPending[kLbSlots]{};
    FVector MeshCentre = FVector::ZeroVector;
    FVector MeshExtent = FVector::ZeroVector;
    mutable FCriticalSection Lock;
    liberafx::CpuSpriteGpuReachTracker Reach;

    // Render thread: reads the finished downloads, then queues one of instances (count instances) when a slot is free.
    // Returns the slot it queued; -1 when it queued none (the reach then stays what the last download measured).
    int32 Update(FRDGBuilder& graph, FRDGBufferRef instances, uint32 count, const FLiberaGpuCpuSpriteFrame& frame)
    {
        const double centre[3]{MeshCentre.X, MeshCentre.Y, MeshCentre.Z};
        const double extent[3]{MeshExtent.X, MeshExtent.Y, MeshExtent.Z};
        auto free = -1;
        for (auto slot = 0; slot < kLbSlots; ++slot)
        {
            if (bPending[slot] && Readbacks[slot].IsReady())
            {
                const auto bytes = Instances[slot] * 64u;
                auto reach = -1.0;
                if (const auto* data = static_cast<const float*>(Readbacks[slot].Get().Lock(bytes)))
                {
                    // #265/#266: a big download (a batch of many effects' sprites) is measured in pieces of 8,192
                    // instances on the game's workers, one rule for every draw (one piece measures here). The reach is
                    // the largest of the pieces', the same bits as one pass.
                    static constexpr uint32 kLbReachPiece = 8192;
                    const auto pieces = int32((Instances[slot] + kLbReachPiece - 1) / kLbReachPiece);
                    if (pieces <= 1)
                        reach = liberafx::cpuSpriteGpuReach(data, Instances[slot], centre, extent, Positions[slot]);
                    else
                    {
                        TArray<double, TInlineAllocator<64>> reaches;
                        reaches.SetNumUninitialized(pieces);
                        const auto total = Instances[slot];
                        const auto& positions = Positions[slot];
                        ParallelFor(pieces, [&](int32 piece)
                        {
                            const auto first = uint32(piece) * kLbReachPiece;
                            reaches[piece] = liberafx::cpuSpriteGpuReach(data + SIZE_T(first) * 16,
                                FMath::Min(kLbReachPiece, total - first), centre, extent, positions);
                        });
                        for (const auto value : reaches) reach = FMath::Max(reach, value);
                    }
                    Readbacks[slot].Get().Unlock();
                }
                bPending[slot] = false;
                FScopeLock guard(&Lock);
                Reach.add(reach);
            }
            if (!bPending[slot] && free < 0) free = slot;
        }
        if (free < 0 || !frame.Positions.valid || count == 0) return -1; // every download in flight: skip, never wait
        Readbacks[free].Enqueue(graph, instances, count * 64u, TEXT("LiberaGpu.CpuSpriteBoundsReadback"));
        Positions[free] = frame.Positions;
        Instances[free] = count;
        bPending[free] = true;
        MeshCentre = frame.MeshCentre;
        MeshExtent = frame.MeshExtent;
        return free;
    }
};
