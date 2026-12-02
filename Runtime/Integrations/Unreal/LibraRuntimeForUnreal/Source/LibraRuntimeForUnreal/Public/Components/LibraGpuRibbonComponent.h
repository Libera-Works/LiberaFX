#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include <memory>
#include "LibraGpuRibbonComponent.generated.h"

class ULibraGpuEffectAsset;
class ULibraGpuEffectRuntime;
class ULibraGpuRibbonAuthority;
class ULibraGpuRibbonDiagnosticAsset;
class FLibraGpuRibbonApprovalEpoch;

// Actual-material gameplay remains native-only. The addable component and
// editor buttons expose ONLY an explicit, limited PIE vertex-RGBA preview;
// no ordinary compiler/MCP capability, CPU or billboard fallback is implied.
UCLASS(NotBlueprintable, ClassGroup = (LibraFX),
    meta = (BlueprintSpawnableComponent, DisplayName = "Libra GPU Ribbon (Limited PIE Preview)"))
class LIBRARUNTIMEFORUNREAL_API ULibraGpuRibbonComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    ULibraGpuRibbonComponent();
    bool StartApprovedRibbon(ULibraGpuEffectAsset* source, ULibraGpuRibbonAuthority* authority, FString& error);
    bool StartApprovedPreview(ULibraGpuEffectAsset* source, ULibraGpuRibbonAuthority* authority, FString& error);
    bool StartDiagnosticPreview(FString& error);
    FString GetPreviewStatus() const;
    UFUNCTION(Category = "Limited PIE Preview",
        meta = (ToolTip = "PIE only. Restart the explicitly approved source snapshot using unlit vertex RGBA. No material, texture, UV or lighting. Performance unmeasured."))
    void ReplayLimitedPIEPreview();
    UFUNCTION(Category = "Limited PIE Preview")
    void StopApprovedRibbon();
    bool IsMaterialInitialized() const;
    bool IsPreviewInitialized() const;
    void BeginPlay() override;
    const FString& GetLastRibbonError() const { return LastRibbonError; }
    void TickComponent(float deltaTime, ELevelTick tickType, FActorComponentTickFunction* tickFunction) override;
    void EndPlay(const EEndPlayReason::Type reason) override;
    void OnUnregister() override;
    void Deactivate() override;
    void BeginDestroy() override;
#if WITH_EDITOR
    void PostEditChangeProperty(FPropertyChangedEvent& event) override;
#endif
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview")
    bool bEnableLimitedPIEPreview = false;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview",
        meta = (ToolTip = "Experimental PIE authored-material preview for approved GPU Ribbon assets. Revokes on material edit/recompilation."))
    bool bEnableExperimentalMaterialPIEPreview = false;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview",
        meta = (ToolTip = "Explicit diagnostic .lfxp imported using the GPU PIE diagnostic menu. No material authority or manual SHA registration."))
    TObjectPtr<ULibraGpuRibbonDiagnosticAsset> Diagnostic;
    UPROPERTY(EditAnywhere, Transient, Category = "Limited PIE Preview",
        meta = (ToolTip = "Vertex color only, PIE/UE5.8/DX12/single GPU/identity actor. No Live Coding, manual unload, global shader replacement or device reset, including pending retirement after Stop/PIE. Native modules stay loaded for the editor process. Performance unmeasured."))
    bool bAcceptRestrictedDiagnosticHost = false;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview", meta = (EditCondition = "bEnableLimitedPIEPreview"))
    TObjectPtr<ULibraGpuEffectAsset> PreviewSource;
    UPROPERTY(EditAnywhere, Category = "Limited PIE Preview", meta = (EditCondition = "bEnableLimitedPIEPreview"))
    TObjectPtr<ULibraGpuRibbonAuthority> PreviewOwner;
    UPROPERTY(VisibleAnywhere, Transient, Category = "Limited PIE Preview")
    FText PreviewLimitations;
private:
    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuEffectRuntime> Runtime;
    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuEffectAsset> Source;
    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuRibbonAuthority> Authority;
    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuRibbonDiagnosticAsset> ActiveDiagnostic;
    std::shared_ptr<FLibraGpuRibbonApprovalEpoch> Epoch;
    UPROPERTY(VisibleAnywhere, Transient, Category = "Limited PIE Preview")
    FString LastRibbonError;
};
