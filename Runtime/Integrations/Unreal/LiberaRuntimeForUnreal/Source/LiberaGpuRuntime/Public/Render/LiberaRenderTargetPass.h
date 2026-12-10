// Render targets (docs/design/post-process.md §1.2–§1.4, §2.1, #112): sprites under a Render Texture target draw
// into their slot's per-view texture instead of the scene colour. This is the render-thread half: the slot texture
// of one view, the sprite draws into it (the Shader SDK RenderTargetSprite pass, which evaluates Procedural
// Materials with the Procedural module's interpreter) and the copy into a game-registered texture.
#pragma once

#include "CoreMinimal.h"
#include "PixelFormat.h"
#include "RenderGraphFwd.h"
#include "RHIResources.h"
#include "Templates/Function.h"

class FSceneView;
struct FPostProcessingInputs;

enum class ELiberaRenderTargetBlend : uint8
{
    Add,
    Max,
    Alpha,
    // dst × src (a fade quad drawn first, post-process.md §4).
    Multiply
};

/** The instances a GPU sprite renderer produced for one view (render thread): 4 float4 per instance (three host affine
    rows of the unit quad, colour), CustomStride float4 per instance (system channels 4-19). */
struct FLiberaRenderTargetGpuInstances
{
    FRDGBufferRef Instances = nullptr;
    FRDGBufferRef Custom = nullptr;
    uint32 Count = 0;
    uint32 CustomStride = 4;
    // Particles per composition part: the particle index of instance i is i % Capacity.
    uint32 Capacity = 0;
};

/** Render thread: builds a GPU sprite renderer's instances for the view (its Render Graph for that camera). False when
    the program has nothing to draw (stopped, no particles yet). */
using FLiberaRenderTargetGpuSource = TFunction<bool(FRDGBuilder&, const FSceneView&, FLiberaRenderTargetGpuInstances&)>;

/** A sprite renderer's material for a render target draw: a Procedural Material program (Count > 0) evaluated by the
    Procedural module's interpreter, or none (Count 0: the instance colour, as the default sprite's white texture). */
struct FLiberaRenderTargetMaterial
{
    FTextureReferenceRHIRef Program;
    FTextureReferenceRHIRef Textures[4];
    // CPU particles with material links: the custom attribute texture and the particle values texture.
    FTextureReferenceRHIRef Extra;
    FTextureReferenceRHIRef Values;
    uint32 Count = 0, OutputRegister = 0, ExtraCount = 0, ExtraWidth = 0;
    float Time = 0, Emission = 1;
};

/** One sprite renderer's draw into a slot, as of the last game frame (immutable once submitted). */
struct FLiberaRenderTargetSprites
{
    FName Slot;
    // CPU and Direct Draw sprites: 4 float4 per instance, rows relative to Origin (host world).
    TArray<FVector4f> Instances;
    // CustomStride float4 per instance: channels 4-19, then (particle index, 0, 0, 0) when the stride is 5.
    TArray<FVector4f> Custom;
    uint32 CustomStride = 5;
    FVector Origin = FVector::ZeroVector;
    // GPU sprites: built per view on the render thread (Instances is then unused).
    FLiberaRenderTargetGpuSource Gpu;
    FLiberaRenderTargetMaterial Material;
    // The renderer's blend override (ELiberaRenderTargetBlend, the package's target.blend), or -1 for the slot's blend.
    int8 Blend = -1;
};

/** How one slot is drawn in a view: the slot definition's blend, clear and depth test, and the game's format and
    resolution scale (0 < Scale <= 1) of its per-view texture. */
struct FLiberaRenderTargetSlotPass
{
    FName Slot;
    ELiberaRenderTargetBlend Blend = ELiberaRenderTargetBlend::Add;
    FLinearColor Clear = FLinearColor::Transparent;
    bool bDepthTest = true;
    EPixelFormat Format = PF_G16R16F;
    float Scale = 1.0f;
};

/** Render thread, after translucency (PrePostProcessPass_RenderThread). Creates the slot's texture for this view
    (the scene colour's extent × Scale, cleared to the slot's clear value) and draws every sprite renderer into the
    view's rect × Scale with the slot's blend (or each renderer's override) and depth test. Returns null when no renderer drew (nothing to clear
    or consume). OutRect is the view's rect in the slot texture. */
LIBERAGPURUNTIME_API FRDGTextureRef AddLiberaRenderTargetSlotPasses(FRDGBuilder& Graph, const FSceneView& View,
    const FPostProcessingInputs& Inputs, const FLiberaRenderTargetSlotPass& Slot,
    TConstArrayView<TSharedRef<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe>> Sprites, FIntRect& OutRect);

/** Render thread: copies (resamples) the view's slot texture into a game-registered texture, or clears it to the
    slot's clear value when nothing drew (SlotTexture null). Destination is the texture's RHI render target. */
LIBERAGPURUNTIME_API void AddLiberaRenderTargetCopyPass(FRDGBuilder& Graph, const FSceneView& View, FRDGTextureRef SlotTexture,
    FIntRect SlotRect, FRHITexture* Destination, const FLinearColor& Clear);
