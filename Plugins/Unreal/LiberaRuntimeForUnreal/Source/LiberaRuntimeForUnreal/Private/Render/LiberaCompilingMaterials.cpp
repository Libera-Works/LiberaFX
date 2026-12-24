#include "LiberaCompilingMaterials.h"

#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace LiberaCompilingMaterials
{
#if WITH_EDITOR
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

