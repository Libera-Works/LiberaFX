#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "LibraGpuRibbonDiagnosticFactory.generated.h"

class ULibraGpuRibbonDiagnosticAsset;
class ULibraRibbonProjectAuthority;

// Explicit menu only. Ordinary .lfxp automatic import must not choose this lane.
UCLASS()
class ULibraGpuRibbonDiagnosticFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()
public:
    ULibraGpuRibbonDiagnosticFactory();
    UPROPERTY(EditAnywhere, Category = "GPU PIE diagnostic | NOT material approval",
        meta = (ToolTip = "Optional existing anchor matching the ready project. Empty creates a diagnostic-only anchor from the independent ready-project settings, NOT the incoming package. Never creates material/cooked approval. No manual UUIDs or hashes needed."))
    TObjectPtr<ULibraRibbonProjectAuthority> ProjectAuthority;
    bool ConfigureProperties() override;
    bool FactoryCanImport(const FString& filename) override;
    UObject* FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
        EObjectFlags flags, const FString& filename, const TCHAR* parms,
        FFeedbackContext* warn, bool& canceled) override;
    bool CanReimport(UObject* object, TArray<FString>& filenames) override;
    void SetReimportPaths(UObject* object, const TArray<FString>& paths) override;
    EReimportResult::Type Reimport(UObject* object) override;
    bool ReimportFromFile(ULibraGpuRibbonDiagnosticAsset& asset, const FString& filename, FString& error);
private:
    TMap<TWeakObjectPtr<UObject>, FString> pendingPaths;
};
