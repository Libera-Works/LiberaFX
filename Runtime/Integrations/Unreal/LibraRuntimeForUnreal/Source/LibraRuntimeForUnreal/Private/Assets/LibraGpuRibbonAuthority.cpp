#include "Assets/LibraGpuRibbonAuthority.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Assets/LibraRibbonMaterialAuthority.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"
#include "HAL/PlatformProperties.h"
#include "Materials/Material.h"
#include "UObject/Package.h"

namespace LibraGpuAuthority
{
    static bool digest(const FString& text)
    {
        if (text.Len() != 64)
        {
            return false;
        }
        for (const auto c : text)
        {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            {
                return false;
            }
        }
        return true;
    }
    static const FLibraGpuRibbonArtifactApproval* find(const ULibraGpuRibbonAuthority& authority,
        const ULibraGpuEffectAsset* source, FString& error)
    {
        if (!IsValid(source) || !IsValid(authority.Project) || authority.Artifacts.Num() > 1024)
        {
            error = TEXT("Missing independent GPU project/source registration.");
            return nullptr;
        }
        const FLibraGpuRibbonArtifactApproval* match = nullptr;
        for (const auto& entry : authority.Artifacts)
        {
            if (!IsValid(entry.Source) || !entry.SystemId.IsValid() || !entry.RendererId.IsValid() ||
                !entry.MaterialResourceId.IsValid() || !IsValid(entry.MaterialAuthority) ||
                !entry.ApprovedMaterialStateId.IsValid() ||
                !digest(entry.ApprovedDeliverySha256) || !digest(entry.ApprovedManifestSha256))
            {
                error = TEXT("GPU owner registry contains an invalid entry.");
                return nullptr;
            }
            if (entry.Source == source)
            {
                if (match)
                {
                    error = TEXT("GPU source must have exactly one owner approval, not ambiguous registrations.");
                    return nullptr;
                }
                match = &entry;
            }
        }
        if (!match)
        {
            error = TEXT("GPU content was not independently approved by the project owner.");
        }
        return match;
    }

    static bool buildApproval(ULibraGpuRibbonAuthority& authority, ULibraGpuEffectAsset* source,
        const FLibraGpuRibbonArtifactApproval* entry, ELibraGpuRibbonHostAdmission admission,
        FLibraGpuRibbonMaterialApproval& result, FString& error)
    {
        // Independently supplied expected IDs, not copied from the descriptor.
        const auto snapshot = source->CreatePrivateRibbonSnapshot(GetTransientPackage(),
            authority.Project->ProjectId, entry->SystemId, error);
        if (!snapshot || snapshot->GetPrivateRibbonDeliverySha256() != entry->ApprovedDeliverySha256 ||
            snapshot->GetPrivateRibbonManifestSha256() != entry->ApprovedManifestSha256)
        {
            error = TEXT("GPU saved raw delivery could not reproduce its approved pair.");
            return false;
        }
        const auto descriptor = snapshot->GetPrivateRibbonDelivery();
        if (!descriptor || descriptor->ProjectId != authority.Project->ProjectId ||
            descriptor->SystemId != entry->SystemId || descriptor->RendererId != entry->RendererId ||
            descriptor->MaterialResourceId != entry->MaterialResourceId ||
            descriptor->BindingValue != entry->MaterialAuthority->ObjectPath.ToString())
        {
            error = TEXT("Re-decoded GPU delivery differs from the independent owner tuple/binding.");
            return false;
        }
        auto approval = FLibraGpuRibbonMaterialApproval{};
        approval.ProjectId = authority.Project->ProjectId;
        approval.SystemId = entry->SystemId;
        approval.RendererId = entry->RendererId;
        approval.MaterialResourceId = entry->MaterialResourceId;
        approval.MaterialStateId = entry->ApprovedMaterialStateId;
        approval.MaterialUniformRevision = entry->ApprovedMaterialUniformRevision;
        approval.RendererFlowId = descriptor->RendererFlowId; // Covered by exact independently approved SHA.
        approval.BindingValue = entry->MaterialAuthority->ObjectPath.ToString();
        approval.Contract = TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1");
        approval.CookedCarrier = entry->bCookedPackage;
        approval.ApprovedDeliverySha256 = entry->ApprovedDeliverySha256;
        approval.ApprovedManifestSha256 = entry->ApprovedManifestSha256;
        approval.HostAdmission = admission;
        approval.ProjectAuthority = authority.Project;
        approval.ContentAuthority = &authority;
        approval.Authority = entry->MaterialAuthority;
        approval.Material = entry->MaterialAuthority->Material;
        approval.Revision = 1;
        approval.Epoch = CreatePrivateRibbonApprovalEpoch(approval.Revision);
        if (!approval.Epoch)
        {
            error = TEXT("GPU-owned per-play approval epoch allocation failed.");
            return false;
        }
        result = MoveTemp(approval);
        error.Reset();
        return true;
    }
}

bool ULibraGpuRibbonAuthority::ValidateRegistration(const ULibraGpuEffectAsset* source, FString& error) const
{
    check(IsInGameThread());
    error.Reset();
    const auto entry = LibraGpuAuthority::find(*this, source, error);
    if (!entry)
    {
        return false;
    }
    if (!Project->ProjectId.IsValid())
    {
        error = TEXT("Independent GPU project identity is missing.");
        return false;
    }
    const auto descriptor = source->GetPrivateRibbonDelivery();
    const auto material = entry->MaterialAuthority->Material.Get();
    auto materialChain = TArray<UMaterialInterface*>{};
    const auto baseMaterial = LibraGpuPrivate::resolveRibbonMaterialSource(material, materialChain);
    if (!descriptor || descriptor->bDiagnosticOnly || descriptor->bCookedCarrier != entry->bCookedPackage ||
        descriptor->ProjectId != Project->ProjectId ||
        descriptor->SystemId != entry->SystemId || descriptor->RendererId != entry->RendererId ||
        descriptor->MaterialResourceId != entry->MaterialResourceId ||
        !source->ValidatePrivateRibbonManifest(error) ||
        source->GetPrivateRibbonDeliverySha256() != entry->ApprovedDeliverySha256 ||
        source->GetPrivateRibbonManifestSha256() != entry->ApprovedManifestSha256 ||
        !baseMaterial || baseMaterial->StateId != entry->ApprovedMaterialStateId ||
        LibraGpuPrivate::ribbonMaterialUniformRevision(materialChain) != entry->ApprovedMaterialUniformRevision ||
        descriptor->BindingValue != entry->MaterialAuthority->ObjectPath.ToString() ||
        descriptor->BindingValue != material->GetPathName() ||
        !Project->AuthorizesGpuMaterial(Project->ProjectId, entry->MaterialResourceId,
            entry->MaterialAuthority, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU LFGD/companion/content/material revision does not match independent approval.");
        }
        return false;
    }
    error.Reset();
    return true;
}

bool ULibraGpuRibbonAuthority::Issue(ULibraGpuEffectAsset* source,
    FLibraGpuRibbonMaterialApproval& result, FString& error)
{
    check(IsInGameThread());
    result = {};
    error.Reset();
    if (GIsEditor)
    {
        error = TEXT("GPU Editor/PIE admission denied: material/texture resource changes, recompilation and module reload lack complete pre-mutation coverage. Cooked approval flags cannot bypass this.");
        return false;
    }
    if (!FPlatformProperties::RequiresCookedData() || !bTrustedImmutableCookedHostApproved ||
        !bNativeOwnerCodeLifetimeApproved ||
        !ValidateRegistration(source, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU issuance requires independent immutable cooked host and native owner code-lifetime approval.");
        }
        return false;
    }
    const auto entry = LibraGpuAuthority::find(*this, source, error);
    const auto cooked = [](const UObject* object)
    {
        return IsValid(object) && object->GetOutermost()->HasAnyPackageFlags(PKG_Cooked);
    };
    if (!entry || !cooked(this) || !cooked(Project) || !cooked(source) ||
        !cooked(entry->MaterialAuthority) || !cooked(entry->MaterialAuthority->Material))
    {
        error = TEXT("GPU authority/project/source/material must be independently approved cooked assets.");
        return false;
    }
    auto materialChain = TArray<UMaterialInterface*>{};
    if (!LibraGpuPrivate::resolveRibbonMaterialSource(entry->MaterialAuthority->Material.Get(), materialChain))
    {
        error = TEXT("GPU material requires a base UMaterial or constant-instance chain without static permutations.");
        return false;
    }
    for (const auto material : materialChain)
    {
        if (!cooked(material))
        {
            error = TEXT("Every GPU constant-instance parent and its base material must be cooked and immutable through retirement.");
            return false;
        }
    }
    return LibraGpuAuthority::buildApproval(*this, source, entry,
        ELibraGpuRibbonHostAdmission::ImmutableCookedV1, result, error);
}

bool ULibraGpuRibbonAuthority::IssueExperimentalPie(ULibraGpuEffectAsset* source,
    FLibraGpuRibbonMaterialApproval& result, FString& error)
{
    check(IsInGameThread());
    result = {};
    error.Reset();
    if (!GIsEditor || !bTrustedRestrictedPIEHostApproved || !bNativeOwnerCodeLifetimeApproved ||
        !ValidateRegistration(source, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Experimental GPU PIE material issuance requires Editor/PIE, restricted-host approval, native owner code-lifetime approval, and valid registration.");
        }
        return false;
    }
    const auto entry = LibraGpuAuthority::find(*this, source, error);
    if (!entry)
    {
        return false;
    }
    return LibraGpuAuthority::buildApproval(*this, source, entry,
        ELibraGpuRibbonHostAdmission::ExperimentalEditorPieV1, result, error);
}

bool ULibraGpuRibbonAuthority::IssuePreview(ULibraGpuEffectAsset* source,
    FLibraGpuRibbonPreviewApproval& result, FString& error)
{
    check(IsInGameThread());
    result = {};
    error.Reset();
    if (IsValid(source) && source->IsRibbonCookedPackage())
    {
        error = TEXT("Cooked GPU .lfxp v9 cannot use PIE/legacy raw-preview approval. Export/import a separate material-free v8 diagnostic; this is not an Editor material preview.");
        return false;
    }
    if (!GIsEditor || !bTrustedRestrictedPIEHostApproved || !IsValid(Project) ||
        !Project->ProjectId.IsValid() || !IsValid(source) || PreviewArtifacts.Num() > 1024)
    {
        error = TEXT("Limited PIE vertex-RGBA preview needs explicit restricted-host and independent source-pair approval. This is NOT material authorization.");
        return false;
    }
    const FLibraGpuRibbonPreviewArtifactApproval* match = nullptr;
    for (const auto& entry : PreviewArtifacts)
    {
        if (!IsValid(entry.Source) || !entry.SystemId.IsValid() || !entry.RendererId.IsValid() ||
            !entry.MaterialResourceId.IsValid() || !LibraGpuAuthority::digest(entry.ApprovedDeliverySha256) ||
            !LibraGpuAuthority::digest(entry.ApprovedManifestSha256))
        {
            error = TEXT("GPU preview registry contains an invalid owner record.");
            return false;
        }
        if (entry.Source == source)
        {
            if (match)
            {
                error = TEXT("GPU preview source has ambiguous independent approvals.");
                return false;
            }
            match = &entry;
        }
    }
    const auto snapshot = match ? source->CreatePrivateRibbonSnapshot(GetTransientPackage(),
        Project->ProjectId, match->SystemId, error) : nullptr;
    const auto descriptor = snapshot ? snapshot->GetPrivateRibbonDelivery() : nullptr;
    if (!match || !descriptor || descriptor->bDiagnosticOnly || descriptor->bCookedCarrier ||
        descriptor->RendererId != match->RendererId ||
        descriptor->MaterialResourceId != match->MaterialResourceId ||
        !snapshot->ValidatePrivateRibbonManifest(error) ||
        snapshot->GetPrivateRibbonDeliverySha256() != match->ApprovedDeliverySha256 ||
        snapshot->GetPrivateRibbonManifestSha256() != match->ApprovedManifestSha256)
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU preview source/pair does not match independent preview approval.");
        }
        return false;
    }
    auto candidate = FLibraGpuRibbonPreviewApproval{};
    candidate.ProjectId = Project->ProjectId;
    candidate.SystemId = match->SystemId;
    candidate.RendererId = match->RendererId;
    candidate.MaterialResourceId = match->MaterialResourceId;
    candidate.ApprovedDeliverySha256 = match->ApprovedDeliverySha256;
    candidate.ApprovedManifestSha256 = match->ApprovedManifestSha256;
    candidate.ProjectAuthority = Project;
    candidate.ContentAuthority = this;
    candidate.TrustedRestrictedEditorHost = true;
    candidate.Contract = TEXT("unreal.gpu-pie-vertex-rgba-preview-v1");
    candidate.Revision = 1;
    candidate.Epoch = CreatePrivateRibbonApprovalEpoch(1);
    if (!candidate.Epoch)
    {
        error = TEXT("GPU preview epoch factory is unavailable.");
        return false;
    }
    result = MoveTemp(candidate);
    return true;
}

void ULibraGpuRibbonAuthority::BeginDestroy()
{
    RevokePrivateRibbonApprovalsFor(this);
    Super::BeginDestroy();
}

#if WITH_EDITOR
void ULibraGpuRibbonAuthority::PreEditChange(FProperty* propertyAboutToChange)
{
    RevokePrivateRibbonApprovalsFor(this);
    Super::PreEditChange(propertyAboutToChange);
}
void ULibraGpuRibbonAuthority::PreEditUndo()
{
    RevokePrivateRibbonApprovalsFor(this);
    Super::PreEditUndo();
}
#endif
