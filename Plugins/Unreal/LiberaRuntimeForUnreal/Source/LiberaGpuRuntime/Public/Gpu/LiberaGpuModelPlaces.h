// #573: where each model of a primitive was drawn in the frame before (docs/design/model-velocity.md). The engine needs it for the
// velocity of opaque and masked models; without it they leave a trail with temporal anti-aliasing. Core finds the places
// (liberafx::gpu_work::addModelPlaces); here are the two tables that it keeps, which exist only while a view asks for the velocity.
#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "Templates/SharedPointer.h"

#include <atomic>

class FSceneInterface;
class FSceneView;
struct FLiberaGpuInstancePlaces;
struct FLiberaGpuModelShare;
struct FPrimitiveSceneDesc;

namespace LiberaModelVelocity
{
// Render thread: a view is about to draw models of ours.
LIBERAGPURUNTIME_API void Look(const FSceneView& view);
// Game thread: one of the last few frames had a view that uses the velocity.
LIBERAGPURUNTIME_API bool IsAsked();
// Render thread: the draws that have tables of places now.
LIBERAGPURUNTIME_API int32 DrawsWithTables();
}

class LIBERAGPURUNTIME_API FLiberaGpuModelPlaces
{
public:
    FLiberaGpuModelPlaces();
    // Game thread. The second primitive of a draw (#625) writes the same particles into the same tables.
    void ShareTables(const FLiberaGpuModelPlaces& first) { Tables = first.Tables; }
    // The number of the tables with at least this many entries for a write of this frame; another one when they are made anew, 0 while nobody asks.
    uint32 Reserve(int32 entries);
    int32 Entries() const; // that they have
    // The primitive's instances are written in this frame, with places or without.
    void Written(uint64 frame, bool places) { LastWrite = frame; bAtRest = !places; }
    // Once the draws of a frame are made: a primitive that got no write in this frame stands still, but the engine keeps the
    // places of its last write, and with them the last velocity. Makes them equal to where the models are now. Waits until that
    // last write has run, because the scene keeps only the newest one. Gives the tables back when nobody asks any more.
    void Rest(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 instances, uint64 frame);

    // Render thread, for the write of share: the rows of the frame before for each of instanceCount instances, relative to origin; null: none.
    FRDGBufferRef Add(FRDGBuilder& graph, const FLiberaGpuInstancePlaces& places, FRDGBufferRef instances, int32 instanceCount,
        const FVector& origin, const FLiberaGpuModelShare& share);
    void Ran(uint64 frame) { LastRun.store(frame, std::memory_order_release); }

private:
    struct FTables;
    TSharedPtr<FTables, ESPMode::ThreadSafe> Tables;
    uint64 LastWrite = 0; // game thread
    bool bAtRest = true;  // game thread
    std::atomic<uint64> LastRun{0};
};
