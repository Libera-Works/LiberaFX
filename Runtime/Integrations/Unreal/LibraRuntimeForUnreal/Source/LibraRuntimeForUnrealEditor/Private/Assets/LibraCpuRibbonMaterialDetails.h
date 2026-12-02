#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

class ULibraRibbonMaterialAuthority;
struct FLibraCpuRibbonImportEntry;

namespace LibraCpuRibbonMaterialSetup
{
    // Fills an empty mapping only; the contract stays None and does not approve it.
    bool PrepareMapping(ULibraRibbonMaterialAuthority& authority, const FString& filename, FString& error);
    // Re-inspects the pair before writing; the selected effect entry must still match.
    bool PrepareEffectMapping(ULibraRibbonMaterialAuthority& authority, const FString& filename,
        const FGuid& projectId, const FString& expectedSha256, const FLibraCpuRibbonImportEntry& entry, FString& error);
}

class FLibraCpuRibbonMaterialDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& builder) override;
};
