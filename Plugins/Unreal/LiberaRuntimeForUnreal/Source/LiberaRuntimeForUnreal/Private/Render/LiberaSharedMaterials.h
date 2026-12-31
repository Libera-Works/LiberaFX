#pragma once

#include "CoreMinimal.h"

class UMaterialInstanceDynamic;

// #300 (docs/design/shared-materials.md): one material instance per (source material, constant values), shared by every
// effect that draws with it. A shared instance is never changed after Share; a draw that sets a parameter later takes its
// own with Own. Game thread. The draws keep the instance alive; the garbage collector takes it after the last one.
namespace LiberaSharedMaterials
{
// The live instance with made's parent and parameter values, or made itself when it is the first (its outer must outlive
// every effect: the transient package).
LIBERARUNTIMEFORUNREAL_API UMaterialInstanceDynamic* Share(UMaterialInstanceDynamic* made);

// A copy of material for one draw alone.
LIBERARUNTIMEFORUNREAL_API UMaterialInstanceDynamic* Own(const UMaterialInstanceDynamic* material, UObject& outer);

// The shared instances alive.
LIBERARUNTIMEFORUNREAL_API int32 Count();
}
