#pragma once

#include "CoreMinimal.h"

// #103: a vertex of FLiberaPointSetMeshBake, as Core's LiberaProceduralModelVertex.
constexpr int32 FloatsPerVertex = 18;

// The number that the mesh stores, as its author painted it and as the other engines and a material here read it: masks are kept in it.
inline FLinearColor VertexColorValue(const FColor& stored) { return stored.ReinterpretAsLinear(); }

inline void AddVertex(TArray<float>& out, const FVector3f& position, const FVector3f& normal, const FVector3f& tangent, float sign,
               const FVector2f& uv0, const FVector2f& uv1, const FLinearColor& color)
{
    const float values[FloatsPerVertex] = {position.X, position.Y, position.Z, normal.X, normal.Y, normal.Z,
        tangent.X, tangent.Y, tangent.Z, sign, uv0.X, uv0.Y, uv1.X, uv1.Y, color.R, color.G, color.B, color.A};
    out.Append(values, FloatsPerVertex);
}
