// #285 stage 2 (docs/design/render-graph-compute.md §1.1): the vertex-expansion route of a CPU Model Renderer, for
// models whose materials lack the instanced-static-mesh usage flag (the plugin never sets it). The retained
// render-thread geometry holds Capacity copies of the model's LOD 0 in local vertex factory buffers; each frame the GPU
// chain's model instances are expanded into them (LiberaCpuModelExpand.usf: transformed positions and tangent frames,
// UVs and vertex colour as they are, the per-instance colour as custom data in UV6 (xy) and UV7 (zw)), and a scene
// proxy draws each section with its own material as it is.
#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"

class FPrimitiveSceneProxy;
class FMeshElementCollector;
class FMaterialRenderProxy;
class FRDGBuilder;
class FRHICommandListBase;
class UStaticMesh;
struct FRDGBuffer;

class LIBERAGPURUNTIME_API FLiberaGpuModelExpansion final
{
public:
    // Game thread: copies of mesh's LOD 0 for up to capacity instances. Null (and why) when the mesh cannot be expanded
    // (no render data, no vertex SRVs on this RHI, too large).
    static TSharedPtr<FLiberaGpuModelExpansion, ESPMode::ThreadSafe> Create(UStaticMesh* mesh, int32 capacity, FString& reason);
    ~FLiberaGpuModelExpansion();
    FLiberaGpuModelExpansion(const FLiberaGpuModelExpansion&) = delete;
    FLiberaGpuModelExpansion& operator=(const FLiberaGpuModelExpansion&) = delete;

    int32 GetCapacity() const;
    int32 NumSections() const;
    // The model's material slot that section draws with.
    int32 SectionMaterial(int32 section) const;
    // The first of the two UV channels carrying the custom data (6: UV6 = xy, UV7 = zw), -1 when the model uses them.
    int32 CustomChannel() const;
    // Bytes the copies hold on the GPU (statistics).
    uint64 Bytes() const;

    // Render thread, in a graph after instances (4 float4 each, count of them) were written: the copies of count
    // instances, drawn from the next scene render on.
    void AddWritePasses(FRDGBuilder& graph, FRDGBuffer* instances, int32 count);
    // Game thread: count instances placed on the CPU (4 float4 each, as the model-instances kernel writes them).
    void WriteRows(TArray<FVector4f> rows, int32 count);
    // Render thread, after the graph of the first AddWritePasses executed: the vertex factory over the buffers.
    void InitAfterWrite(FRHICommandListBase& commandList);
    // Render thread: one mesh batch for section (nothing before the first write).
    void Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material, int32 section, int32 viewIndex,
        FMeshElementCollector& collector) const;
    // Explicit diagnostics: the first count copies' positions (3 floats a vertex) and UVs (TexCoordCount float2 a vertex).
    bool Read(int32 count, TArray<float>& positions, TArray<float>& texCoords, int32& texCoordCount) const;

    struct FState;
    TSharedPtr<FState, ESPMode::ThreadSafe> State;

private:
    FLiberaGpuModelExpansion() = default;
};
