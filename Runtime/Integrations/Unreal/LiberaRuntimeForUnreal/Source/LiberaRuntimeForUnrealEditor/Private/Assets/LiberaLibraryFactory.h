#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "LiberaLibraryFactory.generated.h"

class ULiberaSpawnableAsset;

/** #215: imports a soft Point Set library file (.lfxlib, written beside an exported effect) as a ULiberaLibraryAsset. */
UCLASS()
class ULiberaLibraryFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()

public:
    ULiberaLibraryFactory();
    virtual bool FactoryCanImport(const FString& filename) override;
    virtual UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
        EObjectFlags flags, const FString& filename, const TCHAR* parms,
        FFeedbackContext* warn, bool& outOperationCanceled) override;
    virtual bool CanReimport(UObject* object, TArray<FString>& outFilenames) override;
    virtual void SetReimportPaths(UObject* object, const TArray<FString>& newPaths) override;
    virtual EReimportResult::Type Reimport(UObject* object) override;

    /** Fills the spawnable asset's Soft Libraries with the imported library assets its dependency table names (by id). */
    static void BindSoftLibraries(ULiberaSpawnableAsset& asset);

private:
    static bool ReadLibrary(const FString& filename, TArray<uint8>& bytes);
};
