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
class UTextureRenderTarget2D;

/** #526 (docs/design/post-process.md §5.1): in a world with a LIBERA Post Process Controller, gives each view the materials whose module
    an effect asks for, after the volumes are blended, and each of the view's own material instances its values and buffer. */
class FLiberaPostProcessScreen final : public TSharedFromThis<FLiberaPostProcessScreen, ESPMode::ThreadSafe>
{
public:
    using FValues = TStaticArray<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>; // by number - 1; module 0: off
    struct FBlur // #556: the places of the radial blur, 3 rows each (radialBlurRow)
    {
        TArray<FVector4f> Places;
        float Opacity = 1;
    };

    /** Game thread. Controller null: the world has none, and nothing changes the screen. */
    void SetupView(FSceneView& View, const ALiberaPostProcessController* Controller, const FValues& Values, FBlur&& Blur);
    const FValues* Find(int32 PlayerIndex) const { return LastValues.Find(PlayerIndex); }

    /** Render thread. */
    bool IsControlled() const { return bRenderControlled; }
    void CopyBuffer(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef Slot, float SlotScale) const;
    void DrawBlur(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef SceneDepth) const;

private:
    struct FBuffer
    {
        TStrongObjectPtr<UTextureRenderTarget2D> Texture;
        uint64 Frame = 0;
    };
    enum class EBuffer : uint32 { Distortion, RadialBlur };
    static uint64 Key(uint32 ViewKey, EBuffer Kind) { return uint64(Kind) << 32 | ViewKey; }
    UTextureRenderTarget2D* BufferFor(uint32 ViewKey, EBuffer Kind, FIntPoint Size, EPixelFormat Format);
    FRHITexture* RenderBuffer(const FSceneView& View, EBuffer Kind) const;
    void Prune();

    bool bControlled = false;
    bool bToldUnseen = false;
    TMap<int32, FValues> LastValues;
    TSet<uint32> BlurredViews; // had places in their last frame
    TMap<uint64, FBuffer> Buffers; // Key
    // Render thread.
    bool bRenderControlled = false;
    TMap<uint64, FTextureRenderTargetResource*> RenderBuffers;
    TMap<uint32, TArray<FVector4f>> RenderBlur; // by view
};
