// #351 (docs/design/vertex-animation.md): a Vertex Animation as the instanced model renderers draw it. The mesh is the resting one
// with the box of the whole movement; a "Moving" master of LiberaProceduralMaterial moves its vertices by the frames in Texture.
#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "UObject/StrongObjectPtr.h"
#include <memory>
class UMaterialInstanceDynamic;
class UStaticMesh;
class UTexture2D;

struct FLiberaVertexAnimationModel final
{
    TStrongObjectPtr<UStaticMesh> Mesh;
    TStrongObjectPtr<UTexture2D> Texture; // four 16 bit fractions a texel, as Core writes them
    FLinearColor Shape; // frames, rows a frame, 1 = loops, 1 = pieces
    FLinearColor BoxMin, BoxSize; // host units
    uint64 Bytes = 0;

    // Shared by every effect of the process that plays the same frames in the same axes and units. Null and error otherwise.
    static std::shared_ptr<FLiberaVertexAnimationModel> Find(const std::shared_ptr<const liberafx::vertex_animation::Animation>& animation,
        const liberafx::CoordinateBasis& basis, FString& error);
    void Bind(UMaterialInstanceDynamic& material) const;
};
