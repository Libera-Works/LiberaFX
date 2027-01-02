// #573: where each model of a primitive was drawn in the frame before (docs/design/model-velocity.md). The engine needs it for the
// velocity of opaque and masked models; without it they leave a trail with temporal anti-aliasing. The rule is Core's
// (liberafx/engine/Renderer/LbDrawnPlaces.h); here the scene writer applies it to a table on the GPU, one entry a particle slot.
#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"
#include "Templates/SharedPointer.h"

#include <atomic>

class FSceneInterface;
struct FPrimitiveSceneDesc;

class LIBERAGPURUNTIME_API FLiberaGpuModelPlaces : public TSharedFromThis<FLiberaGpuModelPlaces, ESPMode::ThreadSafe>
{
public:
    ~FLiberaGpuModelPlaces();
    // Game thread: the primitive's instances are written in this frame.
    void Written(uint64 frame) { LastWrite = frame; bAtRest = false; }
    // Game thread, once the draws of a frame are made: a primitive that got no write in this frame stands still, but the engine keeps the
    // places of its last write, and with them the last velocity. Makes them equal to where the models are now. Waits until that
    // last write has run, because the scene keeps only the newest one.
    void Rest(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 instances, uint64 frame);

    // Render thread, for the write of frame: the table of the frame directly before (null: there is none) and a new, empty one.
    struct FTables
    {
        FRDGBufferRef Before = nullptr;
        int32 BeforeRows = 0;
        FVector BeforeOrigin = FVector::ZeroVector; // its places are relative to it
        FRDGBufferRef Now = nullptr;
    };
    FTables Begin(FRDGBuilder& graph, int32 rows, const FVector& origin, uint64 frame);

    static constexpr uint32 kLbRows = 4; // float4 an entry: three of the matrix; mark, age, drawn

private:
    uint64 LastWrite = 0; // game thread
    bool bAtRest = true;  // game thread
    std::atomic<uint64> LastRun{0};
    // Render thread: the table of the last write that ran.
    TRefCountPtr<FRDGPooledBuffer> Table;
    int32 Rows = 0;
    FVector Origin = FVector::ZeroVector;
};
