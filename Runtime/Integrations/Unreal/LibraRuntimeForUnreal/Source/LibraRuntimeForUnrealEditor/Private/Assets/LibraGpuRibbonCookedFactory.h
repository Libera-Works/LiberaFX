#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "Engine/EngineTypes.h"
#include "LibraGpuRibbonCookedFactory.generated.h"

class UMaterialInterface;
class ULibraGpuRibbonCookedAsset;

// Explicit import only, never the default .lfxp factory.
UCLASS()
class ULibraGpuRibbonCookedFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()
public:
    ULibraGpuRibbonCookedFactory();
    UPROPERTY(EditAnywhere, Category = "Independent cooked GPU owner registration",
        meta = (FilePathFilter = "lfxp", ToolTip = "Select the exact pair independently trusted by the project owner. Its companion/hash checks consistency, NOT compiler provenance or a signature. Do not select an untrusted incoming file merely because its own hash matches."))
    FFilePath IndependentlyTrustedPackage;
    UPROPERTY(EditAnywhere, Category = "Independent cooked GPU owner registration",
        meta = (AllowedClasses = "/Script/Engine.Material,/Script/Engine.MaterialInstanceConstant",
            ToolTip = "Exact artifact-bound base material or constant instance. Scalar/vector/Texture2D overrides only, no static permutations or dynamic instances; parent chain is immutable through all retirement."))
    TObjectPtr<UMaterialInterface> Material;
    UPROPERTY(EditAnywhere, Category = "Independent cooked GPU owner registration")
    bool bOwnerIndependentlyReviewedTrustedArtifact = false;
    UPROPERTY(EditAnywhere, Category = "Independent cooked GPU owner registration",
        meta = (ToolTip = "Owner declaration: unlit surface translucent material consumes linear vertex RGBA/UV0 only; constant-instance uniform overrides allowed. No functions, WPO/PDO, scene/world inputs, other UV/custom interpolators, MPC or virtual textures. Validation does not prove these semantics."))
    bool bOwnerApprovesRestrictedMaterialContract = false;
    UPROPERTY(EditAnywhere, Category = "Independent cooked GPU owner registration",
        meta = (ToolTip = "Cooked source/material/instance parameters/parent chain/proxy/textures/authorities remain immutable through ALL submitted RT/GPU retirement, including after Stop. Normal UE texture streaming remains allowed. No all-retired callback exists here."))
    bool bTrustedImmutableCookedHostApproved = false;
    UPROPERTY(EditAnywhere, Category = "Independent cooked GPU owner registration",
        meta = (ToolTip = "Source/authority/control-block native classes and module code remain loaded through all retirement and eventual UObject destruction. No Live Coding, manual unload or hot replacement."))
    bool bNativeOwnerCodeLifetimeApproved = false;
    bool ConfigureProperties() override;
    bool RegisterTrustedArtifact(ULibraGpuRibbonCookedAsset& asset, FString& error);
    bool FactoryCanImport(const FString& filename) override;
    UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
        EObjectFlags flags, const FString& filename, const TCHAR* parms,
        FFeedbackContext* warn, bool& canceled) override;
    bool CanReimport(UObject* object, TArray<FString>& filenames) override;
    void SetReimportPaths(UObject* object, const TArray<FString>& paths) override;
    EReimportResult::Type Reimport(UObject* object) override;
    bool ReimportFromFile(ULibraGpuRibbonCookedAsset& asset, const FString& filename, FString& error);
private:
    TMap<TWeakObjectPtr<UObject>, FString> pendingPaths;
};
