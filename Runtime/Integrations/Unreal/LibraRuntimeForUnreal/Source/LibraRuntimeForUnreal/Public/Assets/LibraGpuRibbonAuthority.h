#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LibraGpuRibbonAuthority.generated.h"

class ULibraGpuEffectAsset;
class ULibraRibbonProjectAuthority;
class ULibraRibbonMaterialAuthority;
struct FLibraGpuRibbonMaterialApproval;
struct FLibraGpuRibbonPreviewApproval;

USTRUCT()
struct FLibraGpuRibbonPreviewArtifactApproval
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    TObjectPtr<ULibraGpuEffectAsset> Source;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    FGuid SystemId;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    FGuid RendererId;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    FGuid MaterialResourceId;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    FString ApprovedDeliverySha256;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    FString ApprovedManifestSha256;
};

// Independent project-owner registration, never populated from imported SHA
// or companion JSON automatically. One exact source/pair/material revision.
USTRUCT()
struct FLibraGpuRibbonArtifactApproval
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    bool bCookedPackage = false;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    TObjectPtr<ULibraGpuEffectAsset> Source;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    FGuid SystemId;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    FGuid RendererId;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    FGuid MaterialResourceId;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    TObjectPtr<ULibraRibbonMaterialAuthority> MaterialAuthority;
    // Base UMaterial StateId, including when ObjectPath binds a constant instance.
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    FGuid ApprovedMaterialStateId;
    // Automatically captured by the same existing owner-registration action.
    // Binds exact MIC parent paths/uniform overrides; empty for a base material.
    UPROPERTY(VisibleAnywhere, Category = "Private GPU Ribbon")
    FString ApprovedMaterialUniformRevision;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    FString ApprovedDeliverySha256;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    FString ApprovedManifestSha256;
};

UCLASS(NotBlueprintable)
class LIBRARUNTIMEFORUNREAL_API ULibraGpuRibbonAuthority : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    TObjectPtr<ULibraRibbonProjectAuthority> Project;
    // Both are independent owner assertions, not consequences of PKG_Cooked.
    // No runtime native/BP asset mutation; sanctioned changes PRE-revoke.
    // Material/proxy/texture immutability and native code lifetime extend
    // through all RT/GPU retirement, not just component Stop. No all-retired
    // signal is provided here; no assumed same-asset mutation/recompile window.
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    bool bTrustedImmutableCookedHostApproved = false;
    // Pinned source/authority classes and their module code remain loaded
    // through ALL retirement and eventual affected UObject/control-block
    // destruction; UObject pins alone do not prove native module lifetime.
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    bool bNativeOwnerCodeLifetimeApproved = false;
    UPROPERTY(EditAnywhere, Category = "Private GPU Ribbon")
    TArray<FLibraGpuRibbonArtifactApproval> Artifacts;

    // Not production approval. Explicit host restriction: no Live Coding,
    // manual unload/global-shader recompilation/device loss during the session.
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview",
        meta = (ToolTip = "Unlit vertex RGBA only. No material/texture/UV/lighting. Forbid Live Coding, manual module unload, global shader replacement and device reset. Source-only implementation; performance unmeasured."))
    bool bTrustedRestrictedPIEHostApproved = false;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    TArray<FLibraGpuRibbonPreviewArtifactApproval> PreviewArtifacts;
    bool IssuePreview(ULibraGpuEffectAsset* source, FLibraGpuRibbonPreviewApproval& result, FString& error);
    void BeginDestroy() override;

    // Structural owner-record/material/pair matching, NOT epoch issuance.
    // Kept distinct for import diagnostics and source-only focused checks.
    bool ValidateRegistration(const ULibraGpuEffectAsset* source, FString& error) const;
    // Native trusted bridge only. Editor/mutable/non-cooked hosts rejected.
    // Fresh GPU per-play token; never emits a CPU approval or a serialized proof.
    bool Issue(ULibraGpuEffectAsset* source, FLibraGpuRibbonMaterialApproval& result, FString& error);
    // Experimental Editor/PIE authored-material bridge. Requires explicit
    // restricted-host and native-lifetime approval, without PKG_Cooked.
    bool IssueExperimentalPie(ULibraGpuEffectAsset* source, FLibraGpuRibbonMaterialApproval& result, FString& error);
#if WITH_EDITOR
    void PreEditChange(FProperty* propertyAboutToChange) override;
    void PreEditUndo() override;
#endif
};
