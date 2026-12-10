// Render targets R4 (docs/design/post-process.md §1.4, #132): mesh draws into a slot texture (LiberaRenderTargetMeshes.usf).
#pragma once

#include "Render/LiberaRenderTargetPass.h"
#include "RenderGraphFwd.h"

class FRHIBlendState;
class FSceneView;
struct FPostProcessingInputs;

namespace LiberaRenderTargetMeshes
{
/** The slot texture's depth for mesh draws: the scene depth itself when the slot has its extent, else a copy point-sampled
    at the slot's resolution (the scene pixel under each slot pixel, as the sprite pass reads it). */
FRDGTextureRef AddDepthPass(FRDGBuilder& Graph, FRDGTextureRef SceneDepth, FIntPoint Extent, FIntRect Rect, float Scale);

/** Draws one primitive's meshes into Target (Rect) with their materials and Blend, depth-tested against Depth (read
    only) when it is not null. Meshes whose material has no slot shaders (not Unlit or translucent, or still compiling)
    are skipped. */
void AddMeshPass(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs, FRDGTextureRef Target,
    FRDGTextureRef Depth, FIntRect Rect, FRHIBlendState* Blend, const FLiberaRenderTargetMeshes& Meshes);
}
