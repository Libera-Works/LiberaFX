#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"

namespace LibraGpuDiagnostic
{
    static TFunction<bool(const FGuid&, FString&)> projectValidator;
    static TArray<TWeakObjectPtr<ULibraGpuRibbonDiagnosticAsset>> issuedKeys;
}

void ULibraGpuRibbonDiagnosticAsset::SetProjectValidator(TFunction<bool(const FGuid&, FString&)> validator)
{
    check(IsInGameThread());
    RevokeAllDiagnostics();
    LibraGpuDiagnostic::projectValidator = MoveTemp(validator);
}

void ULibraGpuRibbonDiagnosticAsset::RevokeAllDiagnostics()
{
    check(IsInGameThread());
    for (const auto& key : LibraGpuDiagnostic::issuedKeys)
    {
        if (const auto asset = key.Get())
        {
            asset->RevokeDiagnosticApprovals();
        }
    }
    LibraGpuDiagnostic::issuedKeys.Reset();
}

void ULibraGpuRibbonDiagnosticAsset::RevokeDiagnosticApprovals()
{
    check(IsInGameThread());
    RevokePrivateRibbonApprovalsFor(this);
    for (const auto& weak : issuedEpochs)
    {
        if (const auto epoch = weak.lock())
        {
            RevokePrivateRibbonApprovalEpoch(epoch);
        }
    }
    issuedEpochs.Reset();
}

bool ULibraGpuRibbonDiagnosticAsset::ImportSnapshot(const TArray<uint8>& bytes, const FString& manifest,
    ULibraRibbonProjectAuthority* project, const FGuid& expectedSystem, FString& error)
{
    check(IsInGameThread());
    RevokeDiagnosticApprovals();
    error.Reset();
    const auto candidate = NewObject<ULibraGpuEffectAsset>(this);
    if (!GIsEditor || !IsValid(project) || !project->ProjectId.IsValid() ||
        !candidate->ImportRibbonDiagnosticPackage(bytes, manifest, project->ProjectId, expectedSystem, error) ||
        candidate->HasDynamicSpawnRate() || candidate->GetAuthoredSpawnRate() < 0)
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU diagnostic needs an explicit project anchor and authored static spawn rate. No material authority is created.");
        }
        candidate->MarkAsGarbage();
        LastImportError = error;
        return false;
    }
    Source = candidate;
    Project = project;
    const auto descriptor = Source->GetPrivateRibbonDelivery();
    SnapshotSha256 = Source->GetPrivateRibbonDeliverySha256();
    CompanionSha256 = Source->GetPrivateRibbonManifestSha256();
    DiagnosticIdentity = FString::Printf(TEXT("PIE VERTEX COLOR ONLY; artist material NOT displayed. Project=%s System=%s Renderer=%s. No compiler-provenance/production approval."),
        *descriptor->ProjectId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *descriptor->SystemId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *descriptor->RendererId.ToString(EGuidFormats::DigitsWithHyphensLower));
    LastImportError.Reset();
    return true;
}

bool ULibraGpuRibbonDiagnosticAsset::IssuePreview(bool restrictedHostAccepted,
    FLibraGpuRibbonPreviewApproval& result, FString& error)
{
    check(IsInGameThread());
    result = {};
    error.Reset();
    const auto descriptor = IsValid(Source) ? Source->GetPrivateRibbonDelivery() : nullptr;
    if (!GIsEditor || !restrictedHostAccepted || !IsValid(Project) || !descriptor ||
        !descriptor->bDiagnosticOnly || descriptor->MaterialResourceId.IsValid() ||
        descriptor->ProjectId != Project->ProjectId ||
        !LibraGpuDiagnostic::projectValidator ||
        !LibraGpuDiagnostic::projectValidator(Project->ProjectId, error) ||
        !Source->ValidatePrivateRibbonManifest(error) ||
        Source->GetPrivateRibbonDeliverySha256() != SnapshotSha256 ||
        Source->GetPrivateRibbonManifestSha256() != CompanionSha256)
    {
        if (error.IsEmpty())
        {
            error = TEXT("Choose an explicitly imported GPU diagnostic for the ready project and accept restricted PIE host conditions. Not material authorization.");
        }
        return false;
    }
    LibraGpuDiagnostic::issuedKeys.RemoveAll([](const auto& key) { return !key.IsValid(); });
    issuedEpochs.RemoveAll([](const auto& epoch) { return epoch.expired(); });
    if (issuedEpochs.Num() >= 64 ||
        (LibraGpuDiagnostic::issuedKeys.Num() >= 1024 && !LibraGpuDiagnostic::issuedKeys.Contains(this)))
    {
        error = TEXT("GPU diagnostic registration bound exceeded.");
        return false;
    }
    auto approval = FLibraGpuRibbonPreviewApproval{};
    approval.ProjectId = descriptor->ProjectId;
    approval.SystemId = descriptor->SystemId;
    approval.RendererId = descriptor->RendererId;
    approval.ApprovedDeliverySha256 = SnapshotSha256;
    approval.ApprovedManifestSha256 = CompanionSha256;
    approval.Contract = TEXT("unreal.gpu-pie-vertex-rgba-preview-v1");
    approval.ProjectAuthority = Project;
    approval.ContentAuthority = this;
    approval.TrustedRestrictedEditorHost = true;
    approval.DiagnosticOnly = true;
    approval.Revision = 1;
    approval.Epoch = CreatePrivateRibbonApprovalEpoch(1);
    if (!approval.Epoch)
    {
        error = TEXT("GPU diagnostic epoch factory is unavailable.");
        return false;
    }
    LibraGpuDiagnostic::issuedKeys.AddUnique(this);
    issuedEpochs.Add(approval.Epoch);
    result = MoveTemp(approval);
    return true;
}

bool ULibraGpuRibbonDiagnosticAsset::CopySnapshotFrom(const ULibraGpuRibbonDiagnosticAsset& candidate, FString& error)
{
    check(IsInGameThread());
    RevokeDiagnosticApprovals();
    const auto descriptor = IsValid(candidate.Source) ? candidate.Source->GetPrivateRibbonDelivery() : nullptr;
    const auto copied = NewObject<ULibraGpuEffectAsset>(this);
    if (&candidate == this || !IsValid(candidate.Project) || !descriptor || !descriptor->bDiagnosticOnly ||
        !copied->CopyPrivateRibbonPairFrom(*candidate.Source, candidate.Project->ProjectId, descriptor->SystemId, error))
    {
        copied->MarkAsGarbage();
        if (error.IsEmpty())
        {
            error = TEXT("GPU diagnostic copy requires a distinct validated diagnostic staging object.");
        }
        LastImportError = error;
        return false;
    }
    Source = copied;
    if (candidate.Project->GetOuter() == &candidate)
    {
        Project = NewObject<ULibraRibbonProjectAuthority>(this); // Never replace a live named inner authority.
        Project->ProjectId = candidate.Project->ProjectId;
    }
    else
    {
        Project = candidate.Project;
    }
    SnapshotSha256 = copied->GetPrivateRibbonDeliverySha256();
    CompanionSha256 = copied->GetPrivateRibbonManifestSha256();
    DiagnosticIdentity = candidate.DiagnosticIdentity;
    LastImportError.Reset();
    return true;
}

void ULibraGpuRibbonDiagnosticAsset::BeginDestroy()
{
    RevokeDiagnosticApprovals();
    Super::BeginDestroy();
}

#if WITH_EDITOR
void ULibraGpuRibbonDiagnosticAsset::PreEditChange(FProperty* propertyAboutToChange)
{
    RevokeDiagnosticApprovals();
    Super::PreEditChange(propertyAboutToChange);
}
void ULibraGpuRibbonDiagnosticAsset::PreEditUndo()
{
    RevokeDiagnosticApprovals();
    Super::PreEditUndo();
}
#endif
