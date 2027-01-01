#pragma once

#include "CoreMinimal.h"
#include "liberafx/Numbers.h"

class FSceneInterface;

// #175 CPU scene-depth collision (docs/design/collide-shapes.md): a small linear depth of a scene's main view, read
// back asynchronously to the game thread (a few frames late, never a stall), for the shared effect world's
// Collide Scene Depth. The view's depth after the base pass is linearized by the scene-depth kernel at every
// step-th texel (at most kMaxSide texels a side) and copied into a ring of readbacks.
struct FLiberaSceneDepthImage
{
    TArray<float> Depth; // Width x Height, row 0 at the top, Unreal units along the view direction, 0 = nothing
    int32 Width = 0;
    int32 Height = 0;
    FMatrix CameraToWorld = FMatrix::Identity; // column convention: M[row][3] is the camera position
    float P00 = 0; // both negative: the view has no perspective (#627)
    float P11 = 0;
};

class LIBERAGPURUNTIME_API FLiberaSceneDepthReadback final
{
public:
    static constexpr int32 kMaxSide = LIBERA_CPU_SCENE_DEPTH_SIDE;
    // Game thread: starts watching scene's views (disabled until SetEnabled(true)).
    explicit FLiberaSceneDepthReadback(FSceneInterface* scene);
    ~FLiberaSceneDepthReadback();
    // Game thread: while disabled no pass runs and no memory is read back.
    void SetEnabled(bool enabled);
    // Game thread: the newest finished image, once (false when nothing new arrived).
    bool Consume(FLiberaSceneDepthImage& out);

    struct FShared;
private:
    TSharedPtr<FShared, ESPMode::ThreadSafe> Shared;
    TSharedPtr<class ISceneViewExtension, ESPMode::ThreadSafe> Extension;
};
