// #625: which of the models that the GPU places one primitive shows. The engine picks the front side once for a whole primitive, so the
// models that mirror their mesh are drawn by a second one (FLiberaNativeInstancedMeshPrimitive::bSplitMirrored). Only the GPU knows
// which ones do: until the first of them is found, the write of the one primitive looks for it, and the answer comes back some frames later.
#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"

#include <atomic>

class FLiberaGpuModelPlaces;

class LIBERAGPURUNTIME_API FLiberaGpuMirrorWatch
{
public:
    FLiberaGpuMirrorWatch();
    ~FLiberaGpuMirrorWatch();
    std::atomic<bool> bFound{false}; // never false again

    // Render thread: the word that the next write sets for a mirrored model; null while an answer is on its way, and once there was one.
    FRDGBufferRef Look(FRDGBuilder& graph);
    // After that write.
    void Ask(FRDGBuilder& graph, FRDGBufferRef word);

private:
    struct FReadback;
    TUniquePtr<FReadback> Readback; // render thread
};

struct FLiberaGpuModelShare
{
    enum class EShows : uint32 { All = 0, Upright = 1, Mirrored = 2 };
    EShows Shows = EShows::All;
    TSharedPtr<FLiberaGpuMirrorWatch, ESPMode::ThreadSafe> Watch; // with All; null: nobody asks
    // #573: the primitive's models have a velocity (one of its materials is opaque or masked); the frame of this write, the tables for it
    // (0: nobody asks, so nothing has moved), and whether the game put the draw somewhere else.
    TSharedPtr<FLiberaGpuModelPlaces, ESPMode::ThreadSafe> Places;
    uint64 Frame = 0;
    uint32 Tables = 0;
    int32 TableEntries = 0;
    bool bPutElsewhere = false;
};
