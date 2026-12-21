#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "Templates/SharedPointer.h"

/** #112 Post Process: hands each view's merged Screen block from SetupView (game thread) to the Libera pass
    (render thread). Views are keyed by FSceneView::GetViewKey(), because the renderer copies the FSceneView the
    game thread set up; views without a view state (key 0) are not tracked. Each update travels as a render command,
    so the render thread sees the block of the frame it is drawing, not one the game thread prepared ahead.
    Create with MakeShared (render commands keep the store alive). */
class LIBERARUNTIMEFORUNREAL_API FLiberaPostProcessViewBlocks final
    : public TSharedFromThis<FLiberaPostProcessViewBlocks, ESPMode::ThreadSafe>
{
public:
    /** Game thread. Active = a Screen takes part in this view this frame; an inactive view drops its block. */
    void Submit(uint32 ViewKey, bool bActive, const float Block[16]);

    /** Render thread. False (and OutBlock untouched) when the view has no active block. */
    bool Find(uint32 ViewKey, float OutBlock[16]) const;

private:
    // Game thread: keys whose last submitted block was active (so idle views send no render commands).
    TSet<uint32> GameThreadActive;
    // Render thread only.
    TMap<uint32, TStaticArray<float, 16>> RenderThreadBlocks;
};
