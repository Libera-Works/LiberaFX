// The buffers of a CPU metaball surface (LiberaSpawnableRenderCpuMetaballs.cpp) and their local vertex factory. They stay
// until the surface is built again: a view or a frame that draws it uploads nothing. The colour is linear light in half
// floats, so it can be above 1 and its alpha below 0 (#567). Where the vertex factory reads its streams as vertex attributes
// (no manual vertex fetch: mobile renderer, some Metal) it takes 8-bit colours only; there it stays from 0 to 1.
#pragma once
#include "CoreMinimal.h"
#include "Math/Float16Color.h"
#include "PackedNormal.h"
#include "RHIFeatureLevel.h"

class FMaterialRenderProxy;
class FMeshElementCollector;
class FPrimitiveSceneProxy;
class FRHICommandListBase;

class FLiberaCpuMetaballSurface
{
public:
    struct FVertices
    {
        TArray<FVector3f> Positions;
        TArray<FPackedNormal> Tangents; // tangent X and Z of each vertex
        TArray<FVector2f> TexCoords;
        TArray<FFloat16Color> Colors;
        TArray<uint32> Indices;

        void Reset(int32 vertices, int32 indices);
        void Add(const FVector3f& position, const FVector3f& tangent, const FVector3f& normal, const FVector2f& uv, const FLinearColor& color);
        uint64 Bytes() const;
    };

    explicit FLiberaCpuMetaballSurface(ERHIFeatureLevel::Type featureLevel);
    ~FLiberaCpuMetaballSurface();
    /// Render thread. turned: the other winding.
    void Upload(FRHICommandListBase& commandList, const FVertices& vertices, bool turned);
    void Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material, int32 viewIndex, FMeshElementCollector& collector) const;

private:
    struct FState;
    TSharedRef<FState, ESPMode::ThreadSafe> State;
};
