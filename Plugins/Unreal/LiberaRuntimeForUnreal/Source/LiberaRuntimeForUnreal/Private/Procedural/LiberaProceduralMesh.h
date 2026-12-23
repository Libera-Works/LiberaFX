// The static mesh that the instanced model renderers draw for a generated model, and the change from effect space to the host's.
#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/renderer/Procedural.h"
class UStaticMesh;

namespace LiberaProceduralMesh
{
// #162: effect space (metres, Y up) into the owner's host space with its real basis (axes and units per metre), like every
// other conversion; the model transforms around these vertices come from the same basis.
FVector Position(const liberafx::CoordinateBasis& basis, const float* value);
FVector3f Direction(const liberafx::CoordinateBasis& basis, const float* value);
// A basis with an odd number of swaps or negated axes. Core's faces point along (b - a) x (c - a); Unreal's, in a space of the
// same hand, the other way. So the winding is turned unless the basis mirrors, which turns it already.
bool Mirrors(const liberafx::CoordinateBasis& basis);
// view in host units with its winding, moved by -pivot: an instance's transform then places the model by its pivot. Both UV
// channels and one material slot. Null and error when the engine cannot build it.
UStaticMesh* Build(const LiberaProceduralModelView& view, const liberafx::CoordinateBasis& basis, const FVector3f& pivot, FString& error);
}
