#pragma once

#include "CoreMinimal.h"
#include "EditorReimportHandler.h"
#include "Factories/Factory.h"
#include "UObject/ICookInfo.h"
#include "LiberaProjectFactory.generated.h"

/** #589: a slot list as JSON (project.lfxsettings, RenderTargets.json or a slot array) as the block that a game reads. Core converts it, by
    the editor's rules. False with OutError when a slot is not valid. */
LIBERARUNTIMEFORUNREALEDITOR_API bool ConvertLiberaRenderTargetSlots(TConstArrayView<uint8> Json, TArray<uint8>& OutBlock, FString& OutError);

/** #589: the globals of a project.lfxsettings as the block that a game reads. False with OutError when one is not valid. */
LIBERARUNTIMEFORUNREALEDITOR_API bool ConvertLiberaGlobals(TConstArrayView<uint8> Json, TArray<uint8>& OutBlock, FString& OutError);

/** The Project Asset of the settings goes into every cooked game (UE::Cook::FDelegates::ModifyCook). The engine happens to cook what a
    config names, but promises it nowhere, and it says nothing when the asset is gone: this fails the cook then. */
LIBERARUNTIMEFORUNREALEDITOR_API void CookLiberaProjectAsset(TArray<UE::Cook::FPackageCookRule>& Rules);

/** #589: imports the LIBERA editor's project.lfxsettings as a ULiberaProjectAsset. */
UCLASS()
class ULiberaProjectFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()

public:
    ULiberaProjectFactory();
    virtual bool FactoryCanImport(const FString& filename) override;
    virtual UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName, EObjectFlags flags, const FString& filename,
        const TCHAR* parms, FFeedbackContext* warn, bool& outOperationCanceled) override;
    virtual bool CanReimport(UObject* object, TArray<FString>& outFilenames) override;
    virtual void SetReimportPaths(UObject* object, const TArray<FString>& newPaths) override;
    virtual EReimportResult::Type Reimport(UObject* object) override;
};
