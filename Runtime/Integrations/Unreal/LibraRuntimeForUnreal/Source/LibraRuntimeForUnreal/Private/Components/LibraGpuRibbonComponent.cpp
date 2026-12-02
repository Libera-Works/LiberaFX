#include "Components/LibraGpuRibbonComponent.h"
#include "Assets/LibraGpuRibbonAuthority.h"
#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuEffectRuntime.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Gpu/LibraGpuRibbonPlacement.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace LibraGpuRibbonComponentPrivate
{
    static bool hidden(const AActor* actor)
    {
        if (!IsValid(actor) || actor->IsHidden())
        {
            return true;
        }
#if WITH_EDITOR
        return actor->IsHiddenEd();
#else
        return false;
#endif
    }
}

ULibraGpuRibbonComponent::ULibraGpuRibbonComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.bTickEvenWhenPaused = true;
    bAutoActivate = false;
    PreviewLimitations = NSLOCTEXT("LibraGpuRibbon", "LimitedPIEPreview",
        "PREVIEW ONLY: unlit linear vertex RGBA; no material/texture/UV/lighting. "
        "Identity-world actor/root only; not standard transparent sorting. "
        "No Live Coding, manual unload, global shader replacement or device reset, including pending retirement after Stop/PIE. "
        "GPU execution/pixels unverified; performance unmeasured.");
}

void ULibraGpuRibbonComponent::BeginPlay()
{
    Super::BeginPlay();
    if (bEnableLimitedPIEPreview && GIsEditor)
    {
        ReplayLimitedPIEPreview();
    }
}

void ULibraGpuRibbonComponent::ReplayLimitedPIEPreview()
{
    auto error = FString{};
    if (!bEnableLimitedPIEPreview)
    {
        StopApprovedRibbon();
        LastRibbonError = TEXT("Limited PIE preview is not explicitly enabled.");
        return;
    }
    if (Diagnostic)
    {
        StartDiagnosticPreview(error);
    }
    else
    {
        StartApprovedPreview(PreviewSource, PreviewOwner, error);
    }
}

bool ULibraGpuRibbonComponent::StartDiagnosticPreview(FString& error)
{
    check(IsInGameThread());
    StopApprovedRibbon();
    error.Reset();
    LastRibbonError.Reset();
    const auto owner = GetOwner();
    auto approval = FLibraGpuRibbonPreviewApproval{};
    if (!bEnableLimitedPIEPreview || PreviewSource || PreviewOwner || !IsRegistered() ||
        !IsValid(owner) || !GetWorld() || GetWorld()->WorldType != EWorldType::PIE ||
        !GetWorld()->Scene || LibraGpuRibbonComponentPrivate::hidden(owner) ||
        !owner->GetActorTransform().Equals(FTransform::Identity, 0.0) ||
        !IsValid(Diagnostic) || !Diagnostic->IssuePreview(bAcceptRestrictedDiagnosticHost, approval, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU diagnostic needs an enabled registered PIE component, visible identity actor, imported diagnostic only (no legacy source/owner), and explicit restricted-host acceptance.");
        }
        LastRibbonError = error;
        return false;
    }
    ActiveDiagnostic = Diagnostic;
    Source = Diagnostic->GetSource();
    Epoch = approval.Epoch;
    Runtime = NewObject<ULibraGpuEffectRuntime>(this);
    Runtime->Initialize(owner);
    if (!Runtime->BeginPrivateRibbonPreview(Source, approval))
    {
        LastRibbonError = Runtime->LastError;
        error = LastRibbonError;
        StopApprovedRibbon();
        return false;
    }
    SetComponentTickEnabled(true);
    return true;
}

FString ULibraGpuRibbonComponent::GetPreviewStatus() const
{
    check(IsInGameThread());
    auto failure = FString{};
    if (!LastRibbonError.IsEmpty())
    {
        return LastRibbonError;
    }
    if (Runtime && Runtime->GetPrivateRibbonFailure(failure))
    {
        return failure;
    }
    if (IsValid(Diagnostic) && !Diagnostic->LastImportError.IsEmpty())
    {
        return Diagnostic->LastImportError;
    }
    if (!Runtime)
    {
        return TEXT("Stopped. PIE vertex-color diagnostic only; artist material NOT displayed.");
    }
    return IsPreviewInitialized() ?
        TEXT("RT initialized (NOT GPU/pixel acknowledgment). PIE vertex color only; artist material NOT displayed.") :
        TEXT("Initializing GPU diagnostic; no generated frame/pixels confirmed.");
}

bool ULibraGpuRibbonComponent::StartApprovedPreview(ULibraGpuEffectAsset* source,
    ULibraGpuRibbonAuthority* authority, FString& error)
{
    check(IsInGameThread());
    StopApprovedRibbon();
    LastRibbonError.Reset();
    error.Reset();
    const auto owner = GetOwner();
    auto approval = FLibraGpuRibbonPreviewApproval{};
    if (!bEnableLimitedPIEPreview || !GIsEditor || !IsRegistered() || !IsValid(owner) ||
        !GetWorld() || GetWorld()->WorldType != EWorldType::PIE ||
        !GetWorld()->Scene || owner->IsHidden() ||
        !owner->GetActorTransform().Equals(FTransform::Identity, 0.0) ||
        !IsValid(authority) || !authority->IssuePreview(source, approval, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Enable limited vertex-RGBA preview on a registered identity-world actor in PIE, with independent preview approval. Production material is NOT supported.");
        }
        LastRibbonError = error;
        return false;
    }
    Source = source;
    Authority = authority;
    Epoch = approval.Epoch;
    Runtime = NewObject<ULibraGpuEffectRuntime>(this);
    Runtime->Initialize(owner);
    if (!Runtime->BeginPrivateRibbonPreview(source, approval))
    {
        error = Runtime->LastError;
        LastRibbonError = error;
        StopApprovedRibbon();
        return false;
    }
    SetComponentTickEnabled(true);
    return true;
}

bool ULibraGpuRibbonComponent::StartApprovedRibbon(ULibraGpuEffectAsset* source,
    ULibraGpuRibbonAuthority* authority, FString& error)
{
    check(IsInGameThread());
    StopApprovedRibbon();
    LastRibbonError.Reset();
    error.Reset();
    const auto owner = GetOwner();
    auto approval = FLibraGpuRibbonMaterialApproval{};
    const auto usePieMaterial = GIsEditor && bEnableExperimentalMaterialPIEPreview &&
        GetWorld() && GetWorld()->WorldType == EWorldType::PIE;
    auto emitterPosition = FVector3f::ZeroVector;
    if (!IsRegistered() || !IsValid(owner) || !GetWorld() || !GetWorld()->Scene ||
        owner->IsHidden() || !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition) ||
        !IsValid(source) || !IsValid(authority) ||
        !(usePieMaterial ? authority->IssueExperimentalPie(source, approval, error)
            : authority->Issue(source, approval, error)))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Private GPU Ribbon requires a registered visible root effect actor with finite float-representable translation and independent GPU authority.");
        }
        LastRibbonError = error;
        return false;
    }
    Source = source;
    Authority = authority;
    Epoch = approval.Epoch;
    Runtime = NewObject<ULibraGpuEffectRuntime>(this);
    Runtime->Initialize(owner);
    if (!Runtime->BeginPrivateRibbon(source, approval))
    {
        LastRibbonError = Runtime->LastError;
        error = LastRibbonError;
        StopApprovedRibbon();
        return false;
    }
    SetComponentTickEnabled(true);
    error.Reset();
    return true; // Initialization admission ONLY, not generated/presented pixels.
}

void ULibraGpuRibbonComponent::StopApprovedRibbon()
{
    check(IsInGameThread());
    if (IsRegistered() && !IsTemplate())
    {
        SetComponentTickEnabled(false);
    }
    RevokePrivateRibbonApprovalEpoch(Epoch);
    if (Runtime)
    {
        Runtime->Stop();
    }
    Runtime = nullptr;
    Source = nullptr;
    Authority = nullptr;
    ActiveDiagnostic = nullptr;
    Epoch.reset();
}

bool ULibraGpuRibbonComponent::IsMaterialInitialized() const
{
    check(IsInGameThread());
    return Runtime && Runtime->IsPrivateRibbonMaterialReady();
}

bool ULibraGpuRibbonComponent::IsPreviewInitialized() const
{
    check(IsInGameThread());
    return Runtime && Runtime->IsPrivateRibbonPreviewReady();
}

#if WITH_EDITOR
void ULibraGpuRibbonComponent::PostEditChangeProperty(FPropertyChangedEvent& event)
{
    StopApprovedRibbon(); // Native snapshot remains pinned by its own fences.
    if (event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ULibraGpuRibbonComponent, Diagnostic))
    {
        PreviewSource = nullptr;
        PreviewOwner = nullptr;
    }
    Super::PostEditChangeProperty(event);
}
#endif

void ULibraGpuRibbonComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (!Runtime)
    {
        return;
    }
    const auto owner = GetOwner();
    auto failure = FString{};
    const auto diagnosticSource = ActiveDiagnostic ? ActiveDiagnostic->GetSource() : nullptr;
    const auto diagnosticDescriptor = IsValid(diagnosticSource) ? diagnosticSource->GetPrivateRibbonDelivery() : nullptr;
    const auto diagnosticInvalid = ActiveDiagnostic &&
        (!IsValid(ActiveDiagnostic->Project) || diagnosticSource != Source || !diagnosticDescriptor ||
            ActiveDiagnostic->Project->ProjectId != diagnosticDescriptor->ProjectId);
    const auto identityOnly = ActiveDiagnostic != nullptr || Runtime->IsPrivateRibbonPreviewReady();
    auto emitterPosition = FVector3f::ZeroVector;
    if (diagnosticInvalid || LibraGpuRibbonComponentPrivate::hidden(owner) ||
        !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition, identityOnly) ||
        Runtime->GetPrivateRibbonFailure(failure))
    {
        LastRibbonError = diagnosticInvalid ?
            TEXT("GPU diagnostic project/authority/source changed; explicit valid reimport/replay required.") :
            failure.IsEmpty() ?
                LibraGpuPrivate::worldRibbonPlacementError(identityOnly) : failure;
        StopApprovedRibbon();
        return;
    }
    if (deltaTime > 0 && !GetWorld()->IsPaused())
    {
        Runtime->Tick(deltaTime);
    }
    if (Runtime->GetPrivateRibbonFailure(failure))
    {
        LastRibbonError = failure;
        StopApprovedRibbon();
    }
}

void ULibraGpuRibbonComponent::EndPlay(const EEndPlayReason::Type reason)
{
    StopApprovedRibbon();
    Super::EndPlay(reason);
}
void ULibraGpuRibbonComponent::OnUnregister()
{
    StopApprovedRibbon();
    Super::OnUnregister();
}
void ULibraGpuRibbonComponent::Deactivate()
{
    StopApprovedRibbon();
    Super::Deactivate();
}
void ULibraGpuRibbonComponent::BeginDestroy()
{
    StopApprovedRibbon();
    Super::BeginDestroy();
}
