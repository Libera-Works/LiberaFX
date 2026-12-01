#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

class ULibraRibbonProjectAuthority;

namespace LibraCpuRibbonOwnerApproval
{
    bool InitializeEmptyProject(ULibraRibbonProjectAuthority& project, FString& error);
}

class FLibraCpuRibbonProjectDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& builder) override;
};
