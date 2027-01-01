// GPU Metaball Renderer surface (docs/design/metaball-renderer.md): the retained render-thread geometry
// one renderer draws. The metaball compute (FLiberaGpuEffectRuntime::WriteMetaballSurface) writes its
// vertex buffers and indexed indirect arguments each frame; a scene proxy draws it with its material
// through Draw, so the vertex count never comes back to the CPU.
#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"

class FPrimitiveSceneProxy;
class FMeshElementCollector;
class FMaterialRenderProxy;

class LIBERAGPURUNTIME_API FLiberaGpuMetaballSurface final
{
public:
    // maxVertices: liberafx::metaball::GpuVertexBudget of the renderer's max grid resolution. uvChannels: 1, or 4 for a ribbon
    // with a Procedural Material (#341): UV1 the segment's first value row and the place along it, UV2 and UV3 the exact colour.
    // castsShadows: the vertices that are not used lie in one point, for the views of shadows (Draw).
    FLiberaGpuMetaballSurface(ERHIFeatureLevel::Type featureLevel, uint32 maxVertices, uint32 uvChannels = 1, bool castsShadows = false);
    ~FLiberaGpuMetaballSurface();
    FLiberaGpuMetaballSurface(const FLiberaGpuMetaballSurface&) = delete;
    FLiberaGpuMetaballSurface& operator=(const FLiberaGpuMetaballSurface&) = delete;

    // Render thread: one indirect mesh batch (nothing before the first compute write). turned: the triangles are
    // wound the other way round from Unreal. shadow: a view of a shadow, which with virtual shadow maps has all
    // the triangles (FState::DrawsWholeShadow).
    void Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material, int32 viewIndex,
        FMeshElementCollector& collector, bool turned = false, bool shadow = false) const;

    struct FState;
    // Shared with the render commands that write it; released on the render thread.
    TSharedPtr<FState, ESPMode::ThreadSafe> State;
};
