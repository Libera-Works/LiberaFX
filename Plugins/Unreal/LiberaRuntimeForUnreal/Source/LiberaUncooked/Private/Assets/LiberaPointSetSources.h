#pragma once

#include "CoreMinimal.h"

struct FLiberaPointSetMeshBake;
struct FLiberaPointSetTextureBake;
class ULiberaSpawnableComponent;
class USkeletalMesh;
class UStaticMesh;
class UTexture;

// #103, #102: a mesh or texture that a Point Set reads, from the asset's editor data, and its bake on the component, so that a cooked build
// reads the same (only components of the editor's world are saved).
namespace LiberaPointSetSources
{
bool ReadMesh(UStaticMesh& mesh, FLiberaPointSetMeshBake& out);
bool ReadMesh(USkeletalMesh& mesh, FLiberaPointSetMeshBake& out);
bool ReadTexture(UTexture& texture, FLiberaPointSetTextureBake& out);
void Keep(ULiberaSpawnableComponent& owner, const FLiberaPointSetMeshBake& fresh);
void Keep(ULiberaSpawnableComponent& owner, const FLiberaPointSetTextureBake& fresh);
}
