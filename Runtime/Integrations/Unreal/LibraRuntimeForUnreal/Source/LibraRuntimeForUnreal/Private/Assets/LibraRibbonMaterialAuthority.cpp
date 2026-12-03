#include "LibraRibbonMaterialAuthority.h"

#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "Misc/PackageName.h"
#if WITH_EDITOR
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Render/LibraPrivateCpuRibbonScene.h"
#endif

#if WITH_EDITOR
void ULibraRibbonMaterialAuthority::PreEditChange(FProperty* propertyAboutToChange)
{
    RevokePrivateRibbonApprovalsFor(this);
    RevokePrivateCpuRibbonApprovalsFor(this);
    Super::PreEditChange(propertyAboutToChange);
}

void ULibraRibbonMaterialAuthority::PreEditUndo()
{
    RevokePrivateRibbonApprovalsFor(this);
    RevokePrivateCpuRibbonApprovalsFor(this);
    Super::PreEditUndo();
}
#endif

bool ULibraRibbonMaterialAuthority::Validate(FString& error) const
{
    check(IsInGameThread());
    const auto path = ObjectPath.ToString();
    const auto gpu = Contract == ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1;
    auto materialChain = TArray<UMaterialInterface*>{};
    // CPU contracts intentionally retain their existing base-UMaterial limit.
    const auto baseMaterial = gpu ?
        LibraGpuPrivate::resolveRibbonMaterialSource(Material.Get(), materialChain) :
        Cast<UMaterial>(Material.Get());
    if (!ProjectId.IsValid() || !MaterialResourceId.IsValid() ||
        (Contract != ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1 &&
         Contract != ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1 &&
         Contract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1) ||
        !FPackageName::IsValidObjectPath(path) || !IsValid(Material) || !IsValid(baseMaterial) ||
        Material->GetPathName() != path || Material->GetBlendMode() != BLEND_Translucent ||
        !baseMaterial->StateId.IsValid())
    {
        error = TEXT("Ribbon material authority has an invalid project, resource, object path, material or contract.");
        return false;
    }
    if ((gpu || Contract == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1) &&
        (baseMaterial->MaterialDomain != MD_Surface ||
         !Material->GetShadingModels().HasOnlyShadingModel(MSM_Unlit)))
    {
        error = TEXT("Direct Ribbon requires an unlit surface material.");
        return false;
    }
#if WITH_EDITORONLY_DATA
    // StateId does not prove that a referenced function remains unchanged.
    // Until dependency revisions are bound into the approval, refuse such
    // materials when creating or revalidating an editor import.
    auto functions = TArray<UMaterialFunctionInterface*>{};
    baseMaterial->GetDependentFunctions(functions);
    if (!functions.IsEmpty())
    {
        error = TEXT("Ribbon material functions require a versioned dependency approval.");
        return false;
    }
#endif
    return true;
}
