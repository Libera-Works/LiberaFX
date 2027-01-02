// Render targets (docs/design/post-process.md §1.3, §2.1, #112, #132): what each world draws into its render target
// slots. The game thread submits each sprite renderer's draw (one entry per renderer, replaced every frame), registers
// the mesh sources of primitives under a Render Texture target (Model, Ribbon, Metaball renderers, Engine Material
// sprites; once per primitive) and the slot bindings; render commands carry them to the render thread, where the
// post-process view extension draws every bound slot of a view after translucency, in target.order, and hands the
// distortion composite its input. In Use slots keep each view's texture while anything draws into them.
#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"
#include "Render/LiberaRenderTargetPass.h"
#include "RenderGraphFwd.h"
#include "RendererInterface.h"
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
        // The module Distortion reads the slot (#526).
        bool bDistortion = false;
        // clearMode InUse: each view keeps its texture while anything draws into the slot; when nothing does, the
        // texture is dropped (cleared once: a game texture is cleared).
        bool bInUse = false;
        // A game-registered texture the view's slot is copied into (kept alive by the subsystem while bound).
        FTextureRenderTargetResource* Texture = nullptr;
    };

    /** Game thread: the bound slots (replaces the previous list). */
    void SetSlots(TArray<FSlot> Slots);

    /** Game thread: a new renderer entry key. */
    uint64 NewKey() { return ++LastKey; }

    /** Game thread: a renderer's draw for the next frames, or null to remove it (sprites or meshes). */
    void Submit(uint64 Key, TSharedPtr<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe> Sprites);

    /** Game thread: a primitive's mesh source for slot Slot (#132), until Submit(Key, nullptr). The source runs on the
        render thread and must stay valid until then (the primitive removes it before its scene proxy goes). */
    void SubmitMeshes(uint64 Key, FName Slot, int8 Blend, int32 Order, FPrimitiveComponentId View, FLiberaRenderTargetMeshSource Source);

    /** Game thread: the slots that have a submitted draw (bound or not). */
    TSet<FName> GetSlotsInUse() const;

    /** Render thread: draws every bound slot that has draws for this view, copies slots into registered game
        textures, and returns the distortion composite's input (null when nothing drew into it). */
    FRDGTextureRef Render(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
        float& OutDistortionScale);

private:
    struct FEntry
    {
        FName Slot;
        int8 Blend = -1;
        int32 Order = 0;
        FPrimitiveComponentId View; // #580: only views that draw this Render View's token
        TSharedPtr<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe> Sprites;
        FLiberaRenderTargetMeshSource Meshes;
    };
    // An In Use slot's texture for one view (keyed by slot and view key), and the last frame that drew it.
    struct FKept
    {
        TRefCountPtr<IPooledRenderTarget> Texture;
        uint64 Frame = 0;
        float Scale = 1.0f; // of the slot; at another one the content would be in the wrong place
    };

    uint64 LastKey = 0;
    // Game thread: slot of each submitted, non-empty draw.
    TMap<uint64, FName> GameThreadSlots;
    // Render thread only.
    TArray<FSlot> RenderSlots;
    TMap<uint64, FEntry> RenderEntries;
    TMap<TPair<FName, uint32>, FKept> Kept;
};

/** One renderer's entry in a world's registry; removing the handle removes the draw. */
class LIBERARUNTIMEFORUNREAL_API FLiberaRenderTargetHandle final
{
public:
    FLiberaRenderTargetHandle(const TSharedRef<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe>& InRegistry, FName InSlot,
        int8 InBlend, int32 InOrder, FPrimitiveComponentId InView)
        : Registry(InRegistry), Key(InRegistry->NewKey()), Slot(InSlot), Blend(InBlend), Order(InOrder), View(InView) {}
    ~FLiberaRenderTargetHandle() { Clear(); }
    FLiberaRenderTargetHandle(const FLiberaRenderTargetHandle&) = delete;
    FLiberaRenderTargetHandle& operator=(const FLiberaRenderTargetHandle&) = delete;


    /** Game thread: this frame's draw (its Slot, blend override and order are set here). */
    void Submit(FLiberaRenderTargetSprites&& Sprites);

    /** Game thread: a primitive's meshes drawn into the slot from now on (#132). */
    void SubmitMeshes(FLiberaRenderTargetMeshSource&& Source);

    /** Game thread: draws nothing until the next Submit. */
    void Clear();

private:
    TSharedRef<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> Registry;
    uint64 Key;
    FName Slot;
    int8 Blend = -1;
    int32 Order = 0;
    FPrimitiveComponentId View;
    bool bSubmitted = false;
};
