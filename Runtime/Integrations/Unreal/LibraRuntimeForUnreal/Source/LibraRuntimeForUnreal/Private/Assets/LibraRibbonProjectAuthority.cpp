#include "LibraRibbonProjectAuthority.h"
#include "LibraRibbonMaterialAuthority.h"
#include "LibraSpawnableAsset.h"
#if WITH_EDITOR
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Render/LibraPrivateCpuRibbonScene.h"

void ULibraRibbonProjectAuthority::PreEditChange(FProperty* propertyAboutToChange)
{
    RevokePrivateCpuRibbonApprovalsFor(this);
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
    RevokePrivateCpuRibbonApprovalsFor(this);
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

bool ULibraRibbonProjectAuthority::AuthorizesCpu(const FGuid& projectId, const FGuid& resourceId,
    const ULibraRibbonMaterialAuthority* approval, FString& error) const
{
    return AuthorizesMaterial(projectId, resourceId, approval,
        ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1, error);
}

bool ULibraRibbonProjectAuthority::AuthorizesCpuDirectMaterial(const FGuid& projectId, const FGuid& resourceId,
    const ULibraRibbonMaterialAuthority* approval, FString& error) const
{
    return AuthorizesMaterial(projectId, resourceId, approval,
        ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1, error);
}

bool ULibraRibbonProjectAuthority::AuthorizesCpuDirectArtifact(const FGuid& projectId,
    const FGuid& systemId, const FGuid& rendererId, const FGuid& resourceId,
    const ULibraSpawnableAsset* source, const FString& digest, FString& approvedDigest, FString& error) const
{
    check(IsInGameThread());
    approvedDigest.Reset();
    if (!bCpuDirectImmutableCookedHostApproved || !ProjectId.IsValid() ||
        ProjectId != projectId || !systemId.IsValid() || !rendererId.IsValid() ||
        !resourceId.IsValid() || !IsValid(source) || digest.Len() != 64 ||
        CpuDirectArtifacts.Num() > 1024)
    {
        error = TEXT("CPU Ribbon direct artifact or immutable host is not independently approved.");
        return false;
    }
    for (const auto character : digest)
    {
        if (!((character >= TEXT('0') && character <= TEXT('9')) ||
            (character >= TEXT('a') && character <= TEXT('f'))))
        {
            error = TEXT("CPU Ribbon direct artifact digest must be lowercase SHA-256.");
            return false;
        }
    }
    auto matches = 0;
    auto ownerDigest = FString{};
    for (const auto& entry : CpuDirectArtifacts)
    {
        if (!IsValid(entry.Source) || !entry.SystemId.IsValid() || !entry.RendererId.IsValid() ||
            !entry.MaterialResourceId.IsValid() || entry.ApprovedSha256.Len() != 64)
        {
            error = TEXT("CPU Ribbon direct artifact registry contains an invalid entry.");
            return false;
        }
        if (entry.Source != source)
        {
            continue;
        }
        ++matches;
        if (entry.SystemId != systemId || entry.RendererId != rendererId ||
            entry.MaterialResourceId != resourceId || entry.ApprovedSha256 != digest)
        {
            error = TEXT("CPU Ribbon direct artifact does not match the owner approval.");
            return false;
        }
        ownerDigest = entry.ApprovedSha256;
    }
    if (matches != 1)
    {
        error = TEXT("CPU Ribbon direct artifact must have exactly one independent approval.");
        return false;
    }
    approvedDigest = MoveTemp(ownerDigest);
    return true;
}

bool ULibraRibbonProjectAuthority::AuthorizesCpuDirectEffectArtifact(const FGuid& projectId,
    const ULibraSpawnableAsset* source, TConstArrayView<FLibraCpuRibbonEffectArtifactKey> entries,
    const FString& digest, FString& approvedDigest, FString& error) const
{
    check(IsInGameThread());
    approvedDigest.Reset();
    if (!bCpuDirectImmutableCookedHostApproved || !ProjectId.IsValid() || ProjectId != projectId ||
        !IsValid(source) || digest.Len() != 64 || entries.IsEmpty() || entries.Num() > 8 ||
        CpuDirectArtifacts.Num() > 1024)
    {
        error = TEXT("CPU Ribbon effect artifact or immutable host is not independently approved.");
        return false;
    }
    for (const auto character : digest)
    {
        if (!((character >= TEXT('0') && character <= TEXT('9')) ||
            (character >= TEXT('a') && character <= TEXT('f'))))
        {
            error = TEXT("CPU Ribbon direct artifact digest must be lowercase SHA-256.");
            return false;
        }
    }
    auto matched = TArray<int32>{};
    matched.Init(0, entries.Num());
    auto sourceApprovals = 0;
    for (const auto& approval : CpuDirectArtifacts)
    {
        if (!IsValid(approval.Source) || !approval.SystemId.IsValid() || !approval.RendererId.IsValid() ||
            !approval.MaterialResourceId.IsValid() || approval.ApprovedSha256.Len() != 64)
        {
            error = TEXT("CPU Ribbon direct artifact registry contains an invalid entry.");
            return false;
        }
        if (approval.Source != source)
        {
            continue;
        }
        ++sourceApprovals;
        int32 found = INDEX_NONE;
        for (auto index = 0; index < entries.Num(); ++index)
        {
            if (entries[index].SystemId == approval.SystemId && entries[index].RendererId == approval.RendererId &&
                entries[index].MaterialResourceId == approval.MaterialResourceId)
            {
                found = index;
                break;
            }
        }
        if (found == INDEX_NONE || approval.ApprovedSha256 != digest)
        {
            error = TEXT("CPU Ribbon effect artifact approval does not match one of its entries.");
            return false;
        }
        ++matched[found];
    }
    for (const auto count : matched)
    {
        if (count != 1)
        {
            error = TEXT("Every CPU Ribbon effect entry needs exactly one independent owner approval.");
            return false;
        }
    }
    if (sourceApprovals != entries.Num())
    {
        error = TEXT("CPU Ribbon effect approvals do not list exactly its entries.");
        return false;
    }
    approvedDigest = digest;
    return true;
}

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
