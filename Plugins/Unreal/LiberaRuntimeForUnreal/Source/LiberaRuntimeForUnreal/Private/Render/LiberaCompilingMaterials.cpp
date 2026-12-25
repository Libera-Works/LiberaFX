#include "LiberaCompilingMaterials.h"

#include "HAL/IConsoleManager.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace LiberaCompilingMaterials
{
#if WITH_EDITOR
static TAutoConsoleVariable<int32> CVarLiberaMaterialsOnDemand(TEXT("Libera.Materials.OnDemand"), 2,
    TEXT("When the editor compiles the shaders of LIBERA FX's alpha and additive materials: 0 all at its start, 1 each when something is first drawn with it, 2 (default) as 1, but as 0 in an unattended run or a commandlet."));

void PrepareMaster(UMaterial& material)
{
    const auto setting = CVarLiberaMaterialsOnDemand.GetValueOnGameThread();
    const auto wanted = setting == 1 || (setting != 0 && !FApp::IsUnattended() && !IsRunningCommandlet());
    const auto unseen = material.MaterialDomain == MD_Surface && (material.BlendMode == BLEND_Translucent || material.BlendMode == BLEND_Additive);
    material.ForceRecompileForRendering(wanted && unseen ? EMaterialShaderPrecompileMode::None : EMaterialShaderPrecompileMode::Synchronous);
}

static TArray<TWeakObjectPtr<UMaterialInterface>>& Known()
{
    static TArray<TWeakObjectPtr<UMaterialInterface>> known;
    return known;
}

bool IsCompiling(const UMaterialInterface* material)
{
    if (!material) return false;
    const auto* base = material->GetMaterial();
    return material->IsCompiling() || (base && base->IsCompiling());
}

void Report(const TArray<UMaterialInterface*>& materials, const UObject& effect)
{
    for (auto* material : materials)
    {
        if (Known().Contains(material)) continue;
        Known().Add(material);
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX %s: Unreal still compiles the shaders of %s. Until they are ready, what the effect draws with it is missing or grey. The game does not wait."),
            *effect.GetPathName(), *material->GetPathName());
    }
}

int32 Update()
{
    Known().RemoveAll([](const TWeakObjectPtr<UMaterialInterface>& known)
    {
        const auto* material = known.Get();
        if (IsCompiling(material)) return false;
        if (material) UE_LOG(LogTemp, Display, TEXT("LIBERA FX: the shaders of %s are ready."), *material->GetPathName());
        return true;
    });
    return Known().Num();
}
#else
bool IsCompiling(const UMaterialInterface*) { return false; }
void Report(const TArray<UMaterialInterface*>&, const UObject&) {}
int32 Update() { return 0; }
#endif
}

