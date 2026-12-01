#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

class ULibraRibbonMaterialAuthority;

namespace LibraCpuRibbonMaterialSetup
{
    // Fills an empty mapping only; the contract stays None and does not approve it.
    bool PrepareMapping(ULibraRibbonMaterialAuthority& authority, const FString& filename, FString& error);
}

class FLibraCpuRibbonMaterialDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& builder) override;
};
