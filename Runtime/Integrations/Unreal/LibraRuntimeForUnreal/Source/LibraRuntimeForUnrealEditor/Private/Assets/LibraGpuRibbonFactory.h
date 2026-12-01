#pragma once
#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "LibraGpuRibbonFactory.generated.h"

class ULibraGpuEffectAsset;
class ULibraRibbonProjectAuthority;

// Separate from CPU import. Import NEVER creates owner approvals.
UCLASS()
class ULibraGpuRibbonFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()
public:
    ULibraGpuRibbonFactory();
    UPROPERTY(EditAnywhere, Category = "Independent import expectations")
    TObjectPtr<ULibraRibbonProjectAuthority> ProjectAuthority;
    UPROPERTY(EditAnywhere, Category = "Independent import expectations",
        meta = (ToolTip = "Expected saved GPU system UUID supplied by the owning project, not trusted from incoming JSON."))
    FGuid ExpectedSystemId;
    bool ConfigureProperties() override;
    bool FactoryCanImport(const FString& filename) override;
    UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
        EObjectFlags flags, const FString& filename, const TCHAR* parms,
        FFeedbackContext* warn, bool& canceled) override;
    bool CanReimport(UObject* object, TArray<FString>& filenames) override;
    void SetReimportPaths(UObject* object, const TArray<FString>& paths) override;
    EReimportResult::Type Reimport(UObject* object) override;
    // Explicit owner expectations, bounded read, no package/settings writes.
    // Existing source admission is revoked even when file validation fails.
    static bool ImportPairInto(ULibraGpuEffectAsset& asset, const FString& filename,
        const FGuid& expectedProject, const FGuid& expectedSystem, FString& error);
};
