#pragma once
#include "CoreMinimal.h"
class UMaterialInterface;
class UTexture2D;
namespace LiberaProceduralMaterial
{
    UTexture2D* WhiteTexture();
UMaterialInterface* Resolve(bool additive, bool doubleSided, FString& error, bool particle = false);
// The master of a sprite quad instance (docs/design/sprite-materials.md): particle colour, age, lifetime,
// random and index come from the instance custom data (0-3, 16, 18, 19, 20); the custom attribute blocks
// from the ParticleValues texture when ParticleValuesEnabled is 1 (CPU particles with material links).
UMaterialInterface* ResolveSprite(bool additive, FString& error);
}
