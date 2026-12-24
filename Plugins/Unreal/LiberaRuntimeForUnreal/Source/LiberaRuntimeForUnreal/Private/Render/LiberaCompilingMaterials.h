#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;

// #493: while the editor compiles a material's shaders, nothing is drawn with it (or the engine's default material is), which
// looks like a broken effect. LIBERA FX says so, once a material in the Output Log and in the effect statistics. It never
// waits. Game thread. A cooked game has its shaders: there nothing is ever compiling.
namespace LiberaCompilingMaterials
{
// Its shaders, or its parent's, are being compiled.
bool IsCompiling(const UMaterialInterface* material);

// Logs each of materials that is not known yet, with the effect that wants it.
void Report(const TArray<UMaterialInterface*>& materials, const UObject& effect);

// Logs those that are ready now, and gives the number of the others.
int32 Update();
}
