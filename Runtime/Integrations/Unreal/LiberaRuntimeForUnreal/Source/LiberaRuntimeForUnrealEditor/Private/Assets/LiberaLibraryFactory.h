#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "LiberaLibraryFactory.generated.h"

class ULiberaSpawnableAsset;

/** #215/#244: imports a soft Point Set library file (.lfxpts) as a ULiberaLibraryAsset. An effect's .lfxbundle imports
    its libraries itself (ULiberaBundleFactory); a single .lfxpts is bound by hand in the effect's Soft Libraries. */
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

    /** #244: logs each soft library slot of the asset that has no library bound (name, id and output), or whose bound
        library does not fit. No search: a slot is bound by the .lfxbundle import or by hand. Returns the problem count. */
    static int32 ReportSoftLibraries(const ULiberaSpawnableAsset& asset);

private:
    static bool ReadLibrary(const FString& filename, TArray<uint8>& bytes);
};
