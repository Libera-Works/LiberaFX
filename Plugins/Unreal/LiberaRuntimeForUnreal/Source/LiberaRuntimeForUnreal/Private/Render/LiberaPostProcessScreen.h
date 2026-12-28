#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderGraphFwd.h"
#include "UObject/StrongObjectPtr.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"

class ALiberaPostProcessController;
class FSceneView;
class FTextureRenderTargetResource;

/** #526 (docs/design/post-process.md §5.1): in a world with a LIBERA Post Process Controller, gives each view the materials whose module
    an effect asks for, after the volumes are blended, and each of the view's own material instances its values and buffer. */
class FLiberaPostProcessScreen final : public TSharedFromThis<FLiberaPostProcessScreen, ESPMode::ThreadSafe>
{
public:
    using FValues = TStaticArray<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>; // by number - 1; module 0: off

    /** Game thread. Controller null: the world has none, and nothing changes the screen. */
    void SetupView(FSceneView& View, const ALiberaPostProcessController* Controller, const FValues& Values);
    const FValues* Find(int32 PlayerIndex) const { return LastValues.Find(PlayerIndex); }

    /** Render thread. */
    bool IsControlled() const { return bRenderControlled; }
    void CopyBuffer(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef Slot, float SlotScale) const;

private:
    struct FBuffer
    {
        TStrongObjectPtr<UTextureRenderTarget2D> Texture;
        uint64 Frame = 0;
    };
    UTextureRenderTarget2D* BufferFor(uint32 ViewKey, FIntPoint Size);
    void Prune();

    bool bControlled = false;
    TMap<int32, FValues> LastValues;
    TMap<uint32, FBuffer> Buffers; // by view
    // Render thread.
    bool bRenderControlled = false;
    TMap<uint32, FTextureRenderTargetResource*> RenderBuffers;
};
