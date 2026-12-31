#pragma once

#include "CoreMinimal.h"
#include "EditorReimportHandler.h"
#include "Engine/DeveloperSettings.h"
#include "Factories/Factory.h"
#include "LiberaBundleFactory.generated.h"

class ULiberaSpawnableAsset;

/** #244 (docs/design/shared-libraries.md §5.4): where an imported .lfxbundle puts its Point Set libraries. */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "LIBERA FX Libraries"))
class ULiberaLibraryImportSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** The project's library folder (for example /Game/Libera/Libraries). Each library of an imported .lfxbundle lands
        here as <Library>_<Output>_<id>; an asset already there with that name is reused, or updated when the bundle
        holds a newer revision. Empty: the libraries land in the folder the bundle is imported into. */
    UPROPERTY(Config, EditAnywhere, Category = "Libraries", meta = (ContentDir))
    FDirectoryPath LibraryFolder;

    virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};

/**
 * #244: imports an effect bundle (.lfxbundle: one effect and the .lfxpts files it uses). The effect becomes a
 * ULiberaSpawnableAsset in the folder it is dropped into; each library goes to the project's library folder (or that
 * folder) and is bound to its slot. A reimport updates the libraries the effect's slots refer to, wherever they were moved.
 * No search anywhere: the bundle says which file is which slot.
 */
UCLASS()
class LIBERARUNTIMEFORUNREALEDITOR_API ULiberaBundleFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()

public:
    ULiberaBundleFactory();
    virtual bool FactoryCanImport(const FString& filename) override;
    virtual UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName, EObjectFlags flags, const FString& filename,
        const TCHAR* parms, FFeedbackContext* warn, bool& outOperationCanceled) override;
    virtual bool CanReimport(UObject* object, TArray<FString>& outFilenames) override;
    virtual void SetReimportPaths(UObject* object, const TArray<FString>& newPaths) override;
    virtual EReimportResult::Type Reimport(UObject* object) override;

    /** Sets the asset's package from the bundle's effect and imports, reuses or updates each library in libraryFolder (the
        project setting when empty, then dropFolder), binding it to its slot. Messages name every library by name and id. */
    static bool ImportBundle(ULiberaSpawnableAsset& asset, TConstArrayView<uint8> bundle, const FString& filename, const FString& dropFolder,
        const FString& libraryFolder = FString());

private:
    static bool ReadBundle(const FString& filename, TArray<uint8>& bytes);
};
