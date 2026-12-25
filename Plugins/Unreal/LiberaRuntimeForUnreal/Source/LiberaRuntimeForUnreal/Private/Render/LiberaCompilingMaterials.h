#pragma once

#include "CoreMinimal.h"

class UMaterial;
class UMaterialInterface;

// #493: while the editor compiles a material's shaders, nothing is drawn with it (or the engine's default material is), which
// looks like a broken effect. LIBERA FX says so, once a material in the Output Log and in the effect statistics. It never
// waits. Game thread. A cooked game has its shaders: there nothing is ever compiling.
namespace LiberaCompilingMaterials
{
#if WITH_EDITOR
// #505: asks for the shaders of a LIBERA master the editor has loaded. All of them at once for every master made the first
// start of an editor very long, for materials most projects never draw. An alpha or additive surface now gets each shader
// when something is first drawn with it: until then it is not seen. An opaque or masked one would be seen in the engine's grey,
// so it still asks for all of its own here, as early as it can; so does a decal. So does every master where nobody looks at
// the screen: an unattended run, and a commandlet, the cook among them. Libera.Materials.OnDemand decides otherwise.
void PrepareMaster(UMaterial& material);
#endif

// Its shaders, or its parent's, are being compiled.
bool IsCompiling(const UMaterialInterface* material);

// Logs each of materials that is not known yet, with the effect that wants it.
void Report(const TArray<UMaterialInterface*>& materials, const UObject& effect);

// Logs those that are ready now, and gives the number of the others.
int32 Update();
}
