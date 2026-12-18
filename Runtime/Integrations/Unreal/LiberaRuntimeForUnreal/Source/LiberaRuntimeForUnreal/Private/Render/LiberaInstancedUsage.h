// #285 (docs: drawing.md): sprites and models draw on instanced primitives, which need "Used with Instanced Static
// Meshes" on the material. LIBERA FX reads the flag and never sets it on a user's material; one without it is not drawn,
// and the runtime warning, the statistics and the import check name the material and the fix
// (LiberaSpawnableRenderCpuModelsGpu.cpp).
#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;

namespace LiberaCpuGpuFrames
{
// Whether a material draws on an instanced primitive as it is (its base material has the instanced-static-mesh usage).
bool UsedWithInstances(const UMaterialInterface* material);
// The message for a material that lacks it: what is not drawn, the material and the fix. what: "sprite", "model".
FString InstancedUsageFix(const UMaterialInterface* material, const TCHAR* what);
}
