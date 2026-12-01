#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include <memory>
#include "LibraGpuRibbonDiagnosticAsset.generated.h"

class ULibraGpuEffectAsset;
class ULibraRibbonProjectAuthority;
class UAssetImportData;
struct FLibraGpuRibbonPreviewApproval;
class FLibraGpuRibbonApprovalEpoch;

// Explicit diagnostic consent/snapshot, NOT a material/content-provenance ledger.
UCLASS(NotBlueprintable)
class LIBRARUNTIMEFORUNREAL_API ULibraGpuRibbonDiagnosticAsset : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(VisibleAnywhere, Category = "GPU PIE diagnostic")
    TObjectPtr<ULibraRibbonProjectAuthority> Project;
    UPROPERTY(VisibleAnywhere, Category = "GPU PIE diagnostic")
    FString DiagnosticIdentity;
    UPROPERTY(VisibleAnywhere, Category = "GPU PIE diagnostic")
    FString SnapshotSha256;
    UPROPERTY(VisibleAnywhere, Category = "GPU PIE diagnostic")
    FString CompanionSha256;
    UPROPERTY(VisibleAnywhere, Transient, Category = "GPU PIE diagnostic")
    FString LastImportError;
    bool ImportSnapshot(const TArray<uint8>& bytes, const FString& manifest,
        ULibraRibbonProjectAuthority* project, const FGuid& expectedSystem, FString& error);
    bool CopySnapshotFrom(const ULibraGpuRibbonDiagnosticAsset& candidate, FString& error);
    bool IssuePreview(bool restrictedHostAccepted, FLibraGpuRibbonPreviewApproval& result, FString& error);
    ULibraGpuEffectAsset* GetSource() const { return Source; }
    // Editor adapter supplies a GT-only ready-project check, invoked at start.
    // No disk reads or Editor callbacks are retained by RT/GPU owners.
    static void SetProjectValidator(TFunction<bool(const FGuid&, FString&)> validator);
    static void RevokeAllDiagnostics();
    void RevokeDiagnosticApprovals();
    void BeginDestroy() override;
#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif
#if WITH_EDITOR
    void PreEditChange(FProperty* propertyAboutToChange) override;
    void PreEditUndo() override;
#endif
private:
    UPROPERTY(Instanced)
    TObjectPtr<ULibraGpuEffectAsset> Source;
    TArray<std::weak_ptr<FLibraGpuRibbonApprovalEpoch>> issuedEpochs;
};
