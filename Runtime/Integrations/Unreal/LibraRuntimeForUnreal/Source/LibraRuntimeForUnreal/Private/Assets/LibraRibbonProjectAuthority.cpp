#include "LibraRibbonProjectAuthority.h"
#include "LibraRibbonMaterialAuthority.h"
#include "LibraSpawnableAsset.h"
#if WITH_EDITOR
#include "Gpu/LibraGpuRibbonMaterialApproval.h"

void ULibraRibbonProjectAuthority::PreEditChange(FProperty* propertyAboutToChange)
{
    RevokePrivateRibbonApprovalsFor(this);
    for (const auto& entry : Materials)
    {
        if (IsValid(entry))
        {
            RevokePrivateRibbonApprovalsFor(entry);
        }
    }
    Super::PreEditChange(propertyAboutToChange);
}

void ULibraRibbonProjectAuthority::PreEditUndo()
{
    RevokePrivateRibbonApprovalsFor(this);
    for (const auto& entry : Materials)
    {
        if (IsValid(entry))
        {
            RevokePrivateRibbonApprovalsFor(entry);
        }
    }
    Super::PreEditUndo();
}
#endif

bool ULibraRibbonProjectAuthority::AuthorizesGpuMaterial(const FGuid& projectId, const FGuid& resourceId,
    const ULibraRibbonMaterialAuthority* approval, FString& error) const
{
    return AuthorizesMaterial(projectId, resourceId, approval,
        ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1, error);
}

bool ULibraRibbonProjectAuthority::AuthorizesMaterial(const FGuid& projectId, const FGuid& resourceId,
    const ULibraRibbonMaterialAuthority* approval, ELibraRibbonMaterialContract contract, FString& error) const
{
    check(IsInGameThread());
    if (!ProjectId.IsValid() || ProjectId != projectId || !resourceId.IsValid() ||
        !IsValid(approval) || Materials.Num() > 1024)
    {
        error = TEXT("Ribbon project authority is missing or does not match the delivery.");
        return false;
    }
    auto matches = 0;
    for (const auto& entry : Materials)
    {
        if (!IsValid(entry))
        {
            error = TEXT("Ribbon project authority contains an invalid entry.");
            return false;
        }
        if (entry->ProjectId != ProjectId)
        {
            error = TEXT("Ribbon project authority contains an entry from another project.");
            return false;
        }
        if (entry->MaterialResourceId != resourceId)
        {
            continue;
        }
        if (!entry->Validate(error) || entry->ObjectPath != approval->ObjectPath ||
            entry->Material != approval->Material)
        {
            error = TEXT("Ribbon project material mapping is invalid or ambiguous.");
            return false;
        }
        if (entry->Contract == contract)
        {
            ++matches;
            if (entry != approval)
            {
                error = TEXT("Ribbon project material approval does not match the imported authority.");
                return false;
            }
        }
    }
    if (matches != 1)
    {
        error = TEXT("Ribbon project authority must contain exactly one matching contract approval.");
        return false;
    }
    return true;
}
