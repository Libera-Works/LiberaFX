// #285 (docs: drawing.md): sprites and models draw on instanced primitives, which need "Used with Instanced Static
// Meshes" on the material. In the editor LIBERA FX sets that one flag when an effect uses the material (import, the
// editor world), the way the engine's own particle system sets its usage flags, and logs the material; the user saves
// it. Where it cannot be set (a cooked game, play in editor, a material that turns automatic usage off) a material
// without it is not drawn, and the runtime warning, the statistics and the import check name the material and the fix
// (LiberaSpawnableRenderCpuModelsGpu.cpp).
#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;

namespace LiberaCpuGpuFrames
{
// Whether a material draws on an instanced primitive as it is (its base material has the instanced-static-mesh usage).
LIBERARUNTIMEFORUNREAL_API bool UsedWithInstances(const UMaterialInterface* material);
// The message for a material that lacks it: what is not drawn, the material and the fix. what: "sprite", "model".
LIBERARUNTIMEFORUNREAL_API FString InstancedUsageFix(const UMaterialInterface* material, const TCHAR* what);
// UsedWithInstances, after setting the flag on the base material where the editor allows it (editor, not a game or
// play-in-editor session, the material allows automatic usage, Libera.InstancedUsage.EditorSet on). Game thread.
LIBERARUNTIMEFORUNREAL_API bool EnsureUsedWithInstances(const UMaterialInterface* material);
}
