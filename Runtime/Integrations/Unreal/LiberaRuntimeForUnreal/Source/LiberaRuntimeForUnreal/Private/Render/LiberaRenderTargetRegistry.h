// Render targets (docs/design/post-process.md §1.3, §2.1, #112): what each world draws into its render target slots.
// The game thread submits each sprite renderer's draw (one entry per renderer, replaced every frame) and the slot
// bindings; render commands carry them to the render thread, where the post-process view extension draws every
// bound slot of a view after translucency and hands the distortion composite its input.
#pragma once

#include "CoreMinimal.h"
#include "Render/LiberaRenderTargetPass.h"
#include "RenderGraphFwd.h"
#include "Templates/SharedPointer.h"

class FSceneView;
class FTextureRenderTargetResource;
struct FPostProcessingInputs;

class FLiberaRenderTargetRegistry final : public TSharedFromThis<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe>
{
public:
    /** A bound slot as the render thread draws it. */
    struct FSlot
    {
        FLiberaRenderTargetSlotPass Pass;
        // The slot's consumer is builtin:distortion-composite.
        bool bDistortion = false;
        // A game-registered texture the view's slot is copied into (kept alive by the subsystem while bound).
        FTextureRenderTargetResource* Texture = nullptr;
    };

    /** Game thread: the bound slots (replaces the previous list). */
    void SetSlots(TArray<FSlot> Slots);

    /** Game thread: a new renderer entry key. */
    uint64 NewKey() { return ++LastKey; }

    /** Game thread: a renderer's draw for the next frames, or null to remove it. */
    void Submit(uint64 Key, TSharedPtr<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe> Sprites);

    /** Game thread: the slots that have a submitted draw (bound or not). */
    TSet<FName> GetSlotsInUse() const;

    /** Render thread: draws every bound slot that has sprites for this view, copies slots into registered game
        textures, and returns the distortion composite's input (null when nothing drew into it). */
    FRDGTextureRef Render(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
        float& OutDistortionScale) const;

private:
    uint64 LastKey = 0;
    // Game thread: slot of each submitted, non-empty draw.
    TMap<uint64, FName> GameThreadSlots;
    // Render thread only.
    TArray<FSlot> RenderSlots;
    TMap<uint64, TSharedRef<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe>> RenderSprites;
};

/** One renderer's entry in a world's registry; removing the handle removes the draw. */
class FLiberaRenderTargetHandle final
{
public:
    FLiberaRenderTargetHandle(const TSharedRef<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe>& InRegistry, FName InSlot,
        int8 InBlend = -1)
        : Registry(InRegistry), Key(InRegistry->NewKey()), Slot(InSlot), Blend(InBlend) {}
    ~FLiberaRenderTargetHandle() { Clear(); }
    FLiberaRenderTargetHandle(const FLiberaRenderTargetHandle&) = delete;
    FLiberaRenderTargetHandle& operator=(const FLiberaRenderTargetHandle&) = delete;

    FName GetSlot() const { return Slot; }

    /** Game thread: this frame's draw (its Slot and blend override are set here). */
    void Submit(FLiberaRenderTargetSprites&& Sprites);

    /** Game thread: draws nothing until the next Submit. */
    void Clear();

private:
    TSharedRef<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> Registry;
    uint64 Key;
    FName Slot;
    int8 Blend = -1;
    bool bSubmitted = false;
};
