#include "LiberaCompilingMaterials.h"

#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/App.h"
#include "RHI.h"
#include "ShaderCompiler.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace LiberaCompilingMaterials
{
static TAutoConsoleVariable<int32> CVarLiberaMaterialsOnDemand(TEXT("Libera.Materials.OnDemand"), 2,
    TEXT("When the editor compiles the shaders of LIBERA FX's alpha and additive materials: 0 all at its start, 1 each when something is first drawn with it, 2 (default) as 1, but as 0 in an unattended run or a commandlet."));

// The opaque, masked and decal masters that asked for all of their shaders when they were loaded.
static TArray<TWeakObjectPtr<const UMaterial>>& Solid()
{
    static TArray<TWeakObjectPtr<const UMaterial>> solid;
    return solid;
}

void PrepareMaster(UMaterial& material)
{
    const auto setting = CVarLiberaMaterialsOnDemand.GetValueOnGameThread();
    const auto wanted = setting == 1 || (setting != 0 && !FApp::IsUnattended() && !IsRunningCommandlet());
    const auto unseen = material.MaterialDomain == MD_Surface && (material.BlendMode == BLEND_Translucent || material.BlendMode == BLEND_Additive);
    material.ForceRecompileForRendering(wanted && unseen ? EMaterialShaderPrecompileMode::None : EMaterialShaderPrecompileMode::Synchronous);
    if ((material.MaterialDomain != MD_Surface && material.MaterialDomain != MD_DeferredDecal) || unseen) return;
    Solid().RemoveAll([](const TWeakObjectPtr<const UMaterial>& known) { return !known.IsValid(); });
    Solid().AddUnique(&material);
}

bool IsHeldBack(const UMaterialInterface* material, ERHIFeatureLevel::Type level)
{
    check(IsInGameThread());
    if (!FApp::CanEverRender()) return false; // without a device no shader is compiled
    if (!material || level != GMaxRHIFeatureLevel || !Solid().Contains(material->GetMaterial())) return false; // the level: as in IsOver
    const auto* resource = material->GetMaterialResource(GMaxRHIShaderPlatform);
    return !resource || !resource->IsGameThreadShaderMapComplete();
}

bool IsScreenReady(UMaterialInterface& material, ERHIFeatureLevel::Type level)
{
    check(IsInGameThread());
    if (!FApp::CanEverRender() || level != GMaxRHIFeatureLevel) return true; // the level: as in IsOver
    static TMap<TWeakObjectPtr<UMaterialInterface>, bool> known; // ready once: a later edit shows as it does with any material
    const auto* over = known.Find(&material);
    if (over && *over) return true;
    const auto isReady = [&]
    {
        const auto* resource = material.GetMaterialResource(GMaxRHIShaderPlatform);
        return resource && (resource->IsGameThreadShaderMapComplete() || !resource->GetCompileErrors().IsEmpty());
    };
    auto ready = isReady();
    if (!ready && !over)
    {
        // An instance that changes the place in the post process has shaders of its own; any other has those of its parent.
        auto* owner = &material;
        for (auto* instance = Cast<UMaterialInstance>(owner); instance && !instance->bHasStaticPermutationResource && instance->Parent;
             instance = Cast<UMaterialInstance>(owner)) owner = instance->Parent;
        owner->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
        ready = isReady();
        for (auto item = known.CreateIterator(); item; ++item)
            if (!item->Key.IsValid()) item.RemoveCurrent();
    }
    known.Add(&material, ready);
    return ready;
}

TUniquePtr<ILiberaMaterialWait> FLiberaMaterialWait::Make(TConstArrayView<UMaterialInterface*> materials)
{
    check(IsInGameThread());
    auto wait = MakeUnique<FLiberaMaterialWait>();
    for (const auto* material : materials)
        if (material && Solid().Contains(material->GetMaterial())) wait->Waiting.Add(material->GetRenderProxy());
    if (wait->Waiting.IsEmpty()) return nullptr;
    return wait;
}

bool FLiberaMaterialWait::IsOver(ERHIFeatureLevel::Type level) const
{
    // #391: PrepareMaster asked for the device's level. For another one, the preview of the mobile renderer, Unreal compiles a shader
    // when something is drawn with it, so all of them are never there and the primitive would never be drawn.
    if (level != GMaxRHIFeatureLevel || bOver.load(std::memory_order_relaxed)) return true;
    for (const auto* waiting : Waiting)
    {
        const auto* material = waiting->GetMaterialNoFallback(level);
        if (!material || !material->IsRenderingThreadShaderMapComplete()) return false;
    }
    bOver.store(true, std::memory_order_relaxed);
    return true;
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

bool IsAnyCompiling()
{
    return !Known().IsEmpty() || (GShaderCompilingManager && GShaderCompilingManager->IsCompiling());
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
}

