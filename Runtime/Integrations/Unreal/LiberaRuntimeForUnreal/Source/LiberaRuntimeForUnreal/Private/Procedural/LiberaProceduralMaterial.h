#pragma once
#include "CoreMinimal.h"
class UMaterialInterface;
class UTexture2D;
namespace LiberaProceduralMaterial
{
    UTexture2D* WhiteTexture();
UMaterialInterface* Resolve(bool additive, bool doubleSided, FString& error, bool particle = false);
}
