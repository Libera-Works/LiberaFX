#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "LibraCpuRibbonPreviewFactory.generated.h"

class ULibraSpawnableAsset;

// Explicit diagnostic importer and reimport handler; never imports a production asset.
UCLASS()
class ULibraCpuRibbonPreviewFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()
public:
    ULibraCpuRibbonPreviewFactory();
    virtual bool FactoryCanImport(const FString& filename) override;
    virtual UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
        EObjectFlags flags, const FString& filename, const TCHAR* parms,
        FFeedbackContext* warn, bool& outOperationCanceled) override;
    virtual bool CanReimport(UObject* object, TArray<FString>& outFilenames) override;
    virtual void SetReimportPaths(UObject* object, const TArray<FString>& newPaths) override;
    virtual EReimportResult::Type Reimport(UObject* object) override;
    // Paired with FReimportManager notifications by the editor module.
    void BeginManagedReimport(UObject* object);
    void EndManagedReimport(UObject* object, bool succeeded);
private:
    // Validate the complete candidate before replacing package bytes.
    bool ReimportFromFile(ULibraSpawnableAsset& asset, const FString& filename, FString& error);
    TMap<TWeakObjectPtr<UObject>, FString> managedPreviousPaths;
};
