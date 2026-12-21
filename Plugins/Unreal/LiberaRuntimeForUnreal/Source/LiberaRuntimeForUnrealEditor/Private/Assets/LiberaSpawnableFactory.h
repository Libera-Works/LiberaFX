#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "LiberaSpawnableFactory.generated.h"

class ULiberaSpawnableAsset;

UCLASS()
class ULiberaSpawnableFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()

public:
    ULiberaSpawnableFactory();
    virtual bool FactoryCanImport(const FString& filename) override;
    virtual UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
        EObjectFlags flags, const FString& filename, const TCHAR* parms,
        FFeedbackContext* warn, bool& outOperationCanceled) override;
    virtual bool CanReimport(UObject* object, TArray<FString>& outFilenames) override;
    virtual void SetReimportPaths(UObject* object, const TArray<FString>& newPaths) override;
    virtual EReimportResult::Type Reimport(UObject* object) override;
    void BeginManagedReimport(UObject* object);
    void EndManagedReimport(UObject* object, bool succeeded);

private:
    TMap<TWeakObjectPtr<UObject>, FString> managedCpuDirectPreviousPaths;
    static bool ReadPackage(const FString& filename, TArray<uint8>& bytes);
    static void UpdateImportData(ULiberaSpawnableAsset& asset, const FString& filename);
};
